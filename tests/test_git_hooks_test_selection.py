"""Pre-push test selection, CTest labels and the test catalogue."""

from __future__ import annotations

import json
import re
import subprocess
from pathlib import Path

import pytest

# Puts tools/ on sys.path. The autouse fixture applies only where it is
# imported into a module's namespace, so each module split from
# test_git_hooks.py imports it.
from git_hooks_test_support import (  # noqa: F401
  isolate_git_repository_environment,
)

import git_hooks  # noqa: E402


SHA_A = "a" * 40
SHA_B = "b" * 40
ZEROS = "0" * 40


def test_parse_push_refs_parses_update_and_delete_lines():
  text = (
    f"refs/heads/main {SHA_A} refs/heads/main {SHA_B}\n"
    f"refs/heads/gone {ZEROS} refs/heads/gone {SHA_B}\n"
    f"refs/heads/new {SHA_A} refs/heads/new {ZEROS}\n"
  )
  refs = git_hooks.parse_push_refs(text)
  assert len(refs) == 3
  update, delete, new = refs
  assert update.local_ref == "refs/heads/main"
  assert update.local_sha == SHA_A
  assert update.remote_ref == "refs/heads/main"
  assert update.remote_sha == SHA_B
  assert not update.is_delete() and not update.is_new()
  assert delete.is_delete() and not delete.is_new()
  assert new.is_new() and not new.is_delete()


def test_parse_push_refs_ignores_blank_and_malformed_lines():
  text = f"\nnot a ref line\n{SHA_A}\nrefs/x {SHA_A} refs/x\n"
  assert git_hooks.parse_push_refs(text) == []
  assert git_hooks.parse_push_refs("") == []


def test_pre_push_new_ref_runs_full_suite(monkeypatch):
  # An unresolvable range fails open to the full suite (no bench
  # build: the PR bench-smoke job owns compile rot).
  ref = git_hooks.PushRef("refs/heads/new", SHA_A, "refs/heads/new", ZEROS)
  commands: list[list[str]] = []

  def fake_run(argv, **_kwargs):
    commands.append(argv)
    stdout = f"{SHA_A}\n" if argv == ["git", "rev-parse", "HEAD"] else ""
    return subprocess.CompletedProcess(argv, 0, stdout=stdout)

  monkeypatch.delenv("TESS_PREPUSH_FULL", raising=False)
  monkeypatch.setattr(git_hooks, "read_push_refs", lambda: [ref])
  monkeypatch.setattr(git_hooks, "run", fake_run)

  assert git_hooks.pre_push() == 0
  assert ["ctest", "--preset", "dev"] in commands
  assert all("bench" not in command for command in commands)
  assert ["tools/install_smoke.sh"] not in commands


def test_pre_push_selects_affected_labels(monkeypatch):
  ref = git_hooks.PushRef("refs/heads/x", SHA_A, "refs/heads/x", SHA_B)
  commands: list[list[str]] = []

  def fake_run(argv, **_kwargs):
    commands.append(argv)
    stdout = f"{SHA_A}\n" if argv == ["git", "rev-parse", "HEAD"] else ""
    return subprocess.CompletedProcess(argv, 0, stdout=stdout)

  monkeypatch.delenv("TESS_PREPUSH_FULL", raising=False)
  monkeypatch.setattr(git_hooks, "read_push_refs", lambda: [ref])
  monkeypatch.setattr(
    git_hooks, "push_range_paths",
    lambda _updates, _args: ["include/tess/path/astar.h"],
  )
  monkeypatch.setattr(git_hooks, "run", fake_run)

  assert git_hooks.pre_push() == 0
  selected = [c for c in commands if c[:2] == ["ctest", "--preset"]]
  assert selected == [
    [
      "ctest", "--preset", "dev", "-L",
      "(^|;)(prepush:always|subsystem:path)(;|$)",
    ]
  ]


def test_pre_push_docs_only_builds_without_tests(monkeypatch):
  ref = git_hooks.PushRef("refs/heads/x", SHA_A, "refs/heads/x", SHA_B)
  commands: list[list[str]] = []

  def fake_run(argv, **_kwargs):
    commands.append(argv)
    stdout = f"{SHA_A}\n" if argv == ["git", "rev-parse", "HEAD"] else ""
    return subprocess.CompletedProcess(argv, 0, stdout=stdout)

  monkeypatch.delenv("TESS_PREPUSH_FULL", raising=False)
  monkeypatch.setattr(git_hooks, "read_push_refs", lambda: [ref])
  monkeypatch.setattr(
    git_hooks, "push_range_paths",
    lambda _updates, _args: ["docs/planning/notes.md", "README.md"],
  )
  monkeypatch.setattr(git_hooks, "run", fake_run)

  assert git_hooks.pre_push() == 0
  assert not any(c[0] == "ctest" for c in commands)
  assert ["cmake", "--build", "--preset", "dev"] in commands


def test_pre_push_full_opt_in_overrides_everything(monkeypatch):
  ref = git_hooks.PushRef("refs/heads/x", SHA_A, "refs/heads/x", SHA_B)
  commands: list[list[str]] = []

  def fake_run(argv, **_kwargs):
    commands.append(argv)
    stdout = f"{SHA_A}\n" if argv == ["git", "rev-parse", "HEAD"] else ""
    return subprocess.CompletedProcess(argv, 0, stdout=stdout)

  monkeypatch.setenv("TESS_PREPUSH_FULL", "1")
  monkeypatch.setattr(git_hooks, "read_push_refs", lambda: [ref])
  monkeypatch.setattr(
    git_hooks, "push_range_paths",
    lambda _updates: ["docs/planning/notes.md"],
  )
  monkeypatch.setattr(git_hooks, "run", fake_run)

  assert git_hooks.pre_push() == 0
  assert ["ctest", "--preset", "dev"] in commands
  assert ["tools/install_smoke.sh"] in commands
  assert ["tools/fetchcontent_smoke.sh"] in commands


def _classify(names):
  return git_hooks.classify_push_paths(
    names, frozenset({"tess_path_test", "tess_storage_test"})
  )


def test_classify_subsystem_paths_select_labels():
  verdict, labels = _classify(["include/tess/path/astar.h"])
  assert verdict == "select"
  assert labels == frozenset({"subsystem:path"})


def test_classify_core_and_umbrellas_run_full():
  for name in (
    "include/tess/core/lattice.h",
    "include/tess/storage/world.h",
    "include/tess/tess.h",
    "include/tess/pathfinding.h",
    "include/tess/version.h.in",
  ):
    assert _classify([name])[0] == "full", name


def test_classify_test_source_selects_its_target():
  verdict, labels = _classify(["tests/tess_path_test.cc"])
  assert verdict == "select"
  assert labels == frozenset({"target:tess_path_test"})


def test_classify_unknown_test_source_runs_full():
  assert _classify(["tests/allocation_counter.cc"])[0] == "full"
  assert _classify(["tests/CMakeLists.txt"])[0] == "full"


def test_classify_tools_and_cmake_run_full():
  assert _classify(["tools/git_hooks.py"])[0] == "full"
  assert _classify(["CMakeLists.txt"])[0] == "full"
  assert _classify(["cmake/warnings.cmake"])[0] == "full"


def test_classify_bench_and_examples_build_only():
  verdict, labels = _classify(["bench/tess_bench.cc", "examples/demo.cc"])
  assert verdict == "build-only"
  assert labels == frozenset()


def test_classify_alloc_hooks_source_runs_full():
  # Compiled into dev test targets, not only benchmarks.
  assert _classify(["bench/tess_diagnostics_alloc_hooks.cc"])[0] == "full"


def test_classify_docs_only_is_build_only():
  verdict, _labels = _classify(["docs/planning/x.md", "LICENSE"])
  assert verdict == "build-only"


def test_classify_mixed_inert_and_subsystem_selects():
  verdict, labels = _classify(
    ["docs/x.md", "include/tess/query/span.h"]
  )
  assert verdict == "select"
  assert labels == frozenset({"subsystem:query"})


def test_selection_regex_is_delimiter_anchored_and_always_included():
  regex = git_hooks.selection_regex(frozenset({"subsystem:query"}))
  assert regex == "(^|;)(prepush:always|subsystem:query)(;|$)"
  # Matches both separate and ;-joined label forms, without
  # substring collisions.
  pattern = re.compile(regex)
  assert pattern.search("subsystem:query")
  assert pattern.search("target:tess_x;subsystem:query;subsystem:core")
  assert not pattern.search("subsystem:querytail")
  assert not pattern.search("target:subsystem:query_test")


def test_gtest_targets_parses_real_cmake():
  targets = git_hooks.gtest_targets()
  assert "tess_path_test" in targets
  assert "tess_counter_golden_probe" not in targets


CMAKE_FIXTURE = """
add_executable(tess_alpha_test alpha.cc)
gtest_discover_tests(tess_alpha_test)

add_executable(
  tess_beta_test
  helper.cc
  beta.cc
)
target_link_libraries(tess_beta_test PRIVATE tess::tess)

add_executable(other_tool tool.cc)

add_test(
  NAME tess_package_selection
  COMMAND cmake -P test-package.cmake
)
"""

FRAGMENTS_FIXTURE = {
  "tess_alpha_test.md": "# tess_alpha_test\n\n- `tess_alpha_test`: covers alpha.\n",
  "tess_beta_test.md": "# tess_beta_test\n\n- `tess_beta_test`: covers beta.\n",
  "tess_package_selection.md": (
    "# tess_package_selection\n\n- `tess_package_selection`: covers packaging.\n"
  ),
  "test_tool.py.md": "# test_tool.py\n\n- `tests/test_tool.py`: covers a tool.\n",
}
PYTEST_FIXTURE = ["test_tool.py"]


def test_extract_cmake_test_targets_handles_multiline_forms():
  targets = git_hooks.extract_cmake_test_targets(CMAKE_FIXTURE)
  assert targets == [
    "tess_alpha_test",
    "tess_beta_test",
    "tess_package_selection",
  ]


def test_agents_fragment_issues_empty_when_synchronized():
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, FRAGMENTS_FIXTURE
  )
  assert issues == []


def test_agents_fragment_issues_reports_missing_target_fragment():
  fragments = dict(FRAGMENTS_FIXTURE)
  del fragments["tess_beta_test.md"]
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/tess_beta_test.md: missing fragment for tess_beta_test"
  ]


def test_agents_fragment_issues_reports_missing_pytest_fragment():
  fragments = dict(FRAGMENTS_FIXTURE)
  del fragments["test_tool.py.md"]
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/test_tool.py.md: missing fragment for test_tool.py"
  ]


def test_agents_fragment_issues_reports_orphan_fragment():
  fragments = dict(FRAGMENTS_FIXTURE)
  fragments["tess_gone_test.md"] = "# tess_gone_test\n\n- gone.\n"
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/tess_gone_test.md: no matching test target or"
    " tests/test_*.py file"
  ]


def test_agents_fragment_issues_reports_empty_fragment_body():
  fragments = dict(FRAGMENTS_FIXTURE)
  fragments["tess_beta_test.md"] = "# tess_beta_test\n\n   \n"
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/tess_beta_test.md: fragment body is empty"
  ]


def test_agents_fragment_issues_reports_heading_mismatch():
  fragments = dict(FRAGMENTS_FIXTURE)
  fragments["tess_beta_test.md"] = (
    "# tess_alpha_test\n\n- `tess_beta_test`: covers beta.\n"
  )
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/tess_beta_test.md: first line must be"
    " '# tess_beta_test'"
  ]


def test_agents_fragment_issues_rejects_trailing_heading_whitespace():
  fragments = dict(FRAGMENTS_FIXTURE)
  fragments["tess_beta_test.md"] = (
    "# tess_beta_test \n\n- `tess_beta_test`: covers beta.\n"
  )
  issues = git_hooks.agents_fragment_issues(
    CMAKE_FIXTURE, PYTEST_FIXTURE, fragments
  )
  assert issues == [
    "tests/agents.d/tess_beta_test.md: first line must be"
    " '# tess_beta_test'"
  ]


def test_ci_hook_unit_tests_enumerate_every_pytest_file():
  """The CI pytest invocation lists files explicitly, so a new suite that
  is not added there silently never runs (it has happened four times).
  Pin the enumeration to the tests/test_*.py glob, both directions."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  lines = workflow.splitlines()
  try:
    start = lines.index("          pytest")
  except ValueError:
    raise AssertionError(
      "ci.yml no longer contains the expected 'pytest' invocation line"
    ) from None
  enumerated = set()
  for line in lines[start + 1 :]:
    stripped = line.strip()
    if not stripped.startswith("tests/test_") or not stripped.endswith(
      ".py"
    ):
      break
    enumerated.add(stripped.removeprefix("tests/"))
  present = {path.name for path in (root / "tests").glob("test_*.py")}
  assert enumerated == present, (
    f"missing from ci.yml pytest invocation: {sorted(present - enumerated)}; "
    f"listed but absent on disk: {sorted(enumerated - present)}"
  )


def test_repo_agents_fragments_match_targets_and_pytest_files():
  root = Path(__file__).resolve().parents[1]
  fragments_dir = root / "tests" / "agents.d"
  fragments = {
    path.name: path.read_text() for path in fragments_dir.glob("*.md")
  }
  pytest_names = sorted(
    path.name for path in (root / "tests").glob("test_*.py")
  )
  issues = git_hooks.agents_fragment_issues(
    (root / "CMakeLists.txt").read_text()
    + (root / "tests" / "CMakeLists.txt").read_text(),
    pytest_names,
    fragments,
  )
  assert issues == []


LABELED_CALL_RE = re.compile(
  r"tess_discover_tests\(\s*(\w+)([^)]*)\)", re.MULTILINE
)


def _declared_labels():
  text = (
    git_hooks.REPO_ROOT / "tests" / "CMakeLists.txt"
  ).read_text(encoding="utf-8")
  calls = {}
  for match in LABELED_CALL_RE.finditer(text):
    target, args = match.group(1), match.group(2).split()
    labels = set()
    if "ALWAYS" in args:
      labels.add("prepush:always")
    if "LABELS" in args:
      labels |= {
        f"subsystem:{token}"
        for token in args[args.index("LABELS") + 1:]
      }
    calls[target] = labels
  return calls


def test_every_discovered_target_declares_its_impact():
  # The tested source-to-test mapping (redesign section 6): every
  # target declares subsystems or is explicitly ALWAYS/bare.
  calls = _declared_labels()
  assert set(calls) == set(git_hooks.gtest_targets())
  bare_allowed = {"tess_grid_benchmark_data_test"}
  for target, labels in calls.items():
    subsystems = {
      label.split(":", 1)[1]
      for label in labels
      if label.startswith("subsystem:")
    }
    assert subsystems <= git_hooks.SUBSYSTEM_LABELS, (target, subsystems)
    if not labels:
      assert target in bare_allowed, (
        f"{target} declares no labels; add its impact set"
      )


def test_every_subsystem_has_at_least_one_labeled_test():
  # A subsystem whose changes would select zero tests is a silent
  # under-selection bug — no acknowledged gaps: every subsystem
  # (including gpu and debug) has direct tests.
  covered = set()
  for labels in _declared_labels().values():
    covered |= {
      label.split(":", 1)[1]
      for label in labels
      if label.startswith("subsystem:")
    }
  assert covered == set(git_hooks.SUBSYSTEM_LABELS)


def test_subsystem_vocabulary_matches_include_tree():
  subsystems = {
    child.name
    for child in (git_hooks.REPO_ROOT / "include" / "tess").iterdir()
    if child.is_dir()
  }
  assert subsystems == set(git_hooks.SUBSYSTEM_LABELS)


def test_labels_propagate_into_discovered_tests():
  # Build-level check that CMake actually attached the labels; runs
  # wherever a configured dev build exists (the CI dev job runs it
  # explicitly after building).
  build_dir = git_hooks.REPO_ROOT / "build" / "dev"
  if not (build_dir / "CTestTestfile.cmake").exists():
    pytest.skip("no configured dev build")
  listing = subprocess.run(
    ["ctest", "--test-dir", str(build_dir), "--show-only=json-v1"],
    capture_output=True,
    text=True,
    timeout=600,
  )
  assert listing.returncode == 0
  payload = json.loads(listing.stdout)
  by_label = set()
  path_test_labels = set()
  for test in payload["tests"]:
    props = {
      prop["name"]: prop.get("value")
      for prop in test.get("properties", [])
    }
    labels = set()
    for entry in props.get("LABELS") or []:
      labels |= set(entry.split(";"))
    by_label |= labels
    if "target:tess_path_test" in labels:
      path_test_labels |= labels
  assert "prepush:always" in by_label
  assert {"subsystem:path", "target:tess_path_test"} <= path_test_labels


def test_empty_ref_input_fails_open_to_full():
  assert git_hooks.push_range_paths([]) is None


def test_conditional_target_source_runs_full():
  verdict, _labels = git_hooks.classify_push_paths(
    ["tests/tess_grid_benchmark_data_test.cc"],
    frozenset({"tess_grid_benchmark_data_test"}),
  )
  assert verdict == "full"


def test_workflow_changes_are_not_inert():
  assert _classify([".github/workflows/ci.yml"])[0] == "full"
