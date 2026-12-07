"""Workflow contract tests for the CI that backstops the hooks."""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
from pathlib import Path


# Puts tools/ on sys.path. The autouse fixture applies only where it is
# imported into a module's namespace, so each module split from
# test_git_hooks.py imports it.
from git_hooks_test_support import (  # noqa: F401
  isolate_git_repository_environment,
)



def test_every_checkout_step_disables_persisted_credentials():
  root = Path(__file__).resolve().parents[1]
  workflows = tuple((root / ".github" / "workflows").glob("*.yml"))
  workflow_text = "\n".join(path.read_text() for path in workflows)
  checkout_count = workflow_text.count("uses: actions/checkout@")

  assert checkout_count > 0
  assert workflow_text.count("persist-credentials: false") == checkout_count


def test_documented_checkout_version_matches_workflows():
  root = Path(__file__).resolve().parents[1]
  workflows = tuple((root / ".github" / "workflows").glob("*.yml"))
  workflow_text = "\n".join(path.read_text() for path in workflows)
  checkout_re = re.compile(
    r"uses: actions/checkout@([0-9a-f]{40}) # (v[0-9.]+)"
  )
  checkout_pins = set(checkout_re.findall(workflow_text))

  assert len(checkout_pins) == 1
  revision, version = checkout_pins.pop()
  dependencies = (root / "docs" / "dependencies.md").read_text()
  documented_version = f"Checkout action version: `actions/checkout@{version}`"
  assert documented_version in dependencies
  assert f"`{revision}`" in dependencies


def test_hook_backstop_uses_first_party_python_and_requires_hashes():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  assert "permissions:\n  actions: read\n  contents: read\n" in workflow

  assert (
    "uses: actions/setup-python@"
    "6d4fd22b20465ccc0f7354476588e8df7c9ca0e0" in workflow
  )
  assert 'python-version: "3.12"' in workflow
  assert "--require-hashes" in workflow
  assert "--requirement requirements-dev.txt" in workflow


def _job_body(workflow: str, job_id: str) -> str:
  """Return one job's block, bounded by the next job header.

  Splitting on the job header alone returns the rest of the FILE, so an
  assertion meant for this job can be satisfied by a later one -- which
  is what happened here: the required-jobs block below was matching
  `report-failure`'s identical `needs:` list, so `ci-gate` could have
  dropped a job without failing this test.
  """
  body = workflow.split(f"  {job_id}:\n", 1)[1]
  following = re.search(r"^  [a-z0-9][a-z0-9_-]*:$", body, flags=re.M)
  return body[: following.start()] if following else body


_STEP_SCRIPT = re.compile(
  r"^        run: (?:python3 )?(tools/ci_[a-z0-9_]+\.(?:sh|py))$", re.M
)


def _job_source(workflow: str, job_id: str) -> str:
  """One job's block followed by each tools/ci_* script a step runs whole.

  Long run blocks live in those scripts, so checks of a job's commands
  read them too.
  """
  root = Path(__file__).resolve().parents[1]
  body = _job_body(workflow, job_id)
  scripts = _STEP_SCRIPT.findall(body)
  return body + "".join("\n" + (root / s).read_text() for s in scripts)


def _workflow_run_source(source: str) -> str:
  """Strip exactly the YAML block indentation from embedded source."""
  lines = source.splitlines()
  assert all(not line or line.startswith("          ") for line in lines)
  return "\n".join(line.removeprefix("          ") for line in lines)


def test_dev_example_smoke_count_matches_declared_executables():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  examples = (root / "examples" / "CMakeLists.txt").read_text()
  dev = _job_body(workflow, "dev")
  smoke = dev.split("      - name: Example smoke\n", 1)[1].split(
    "\n      - name:", 1
  )[0]

  targets = re.findall(
    r"^\s*add_executable\(\s*(tess_[A-Za-z0-9_]+)(?=\s|\))",
    examples,
    flags=re.M,
  )
  expected = re.findall(r'test "\$ran" -eq ([0-9]+)', smoke)

  assert targets
  assert len(targets) == len(set(targets))
  assert len(expected) == 1
  assert len(targets) == int(expected[0])


def _reportable_ci_failures(job_results: dict[str, dict[str, str]]) -> str:
  """Execute the failure classifier embedded in the reporter job."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  match = re.search(
    r"failed=\$\(printf '%s' \"\$JOB_RESULTS\" \| python3 -c '\n"
    r"(?P<source>.*?)\n\s*'\)",
    reporter,
    flags=re.S,
  )
  assert match is not None
  source = _workflow_run_source(match.group("source"))
  result = subprocess.run(
    (sys.executable, "-c", source),
    input=json.dumps(job_results),
    check=True,
    capture_output=True,
    text=True,
  )
  return result.stdout.strip()


def _ci_run_is_superseded(
  runs: dict[str, list[dict[str, object]]],
  current_run_number: int,
  event: str = "push",
) -> bool:
  """Execute the reporter's exact newer-equivalent-run classifier."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  start = "# CI_SUPERSESSION_CLASSIFIER_BEGIN\n"
  end = "# CI_SUPERSESSION_CLASSIFIER_END"
  assert start in reporter
  source = _workflow_run_source(
    reporter.split(start, 1)[1].split(end, 1)[0]
  )
  env = {
    **os.environ,
    "CURRENT_RUN_NUMBER": str(current_run_number),
    "GITHUB_EVENT_NAME": event,
    "GITHUB_REF_NAME": "main",
  }
  result = subprocess.run(
    (sys.executable, "-c", source),
    input=json.dumps(runs),
    check=True,
    capture_output=True,
    text=True,
    env=env,
  )
  assert result.stdout.strip() in ("false", "true")
  return result.stdout.strip() == "true"


def test_ci_gate_aggregates_every_required_ci_job():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  ci_gate = _job_body(workflow, "ci-gate")
  required_jobs = (
    "changes",
    "dev",
    "gcc",
    "libcxx",
    "no-exceptions",
    "hooks-backstop",
    "quality",
    "tidy-diff",
    "macos",
    "windows",
    "windows-noexceptions",
    "bench",
  )
  needs = "    needs:\n" + "".join(
    f"      - {job_id}\n" for job_id in required_jobs
  )

  assert "    name: CI Gate\n" in ci_gate
  assert "    if: ${{ always() }}\n" in ci_gate
  assert needs in ci_gate
  assert "      - advisory\n" not in ci_gate
  for job_id in required_jobs:
    result_check = f'test "${{{{ needs.{job_id}.result }}}}" = success'
    assert result_check in ci_gate

  report_failure = _job_body(workflow, "report-failure")
  classifier = re.search(
    r"gate_jobs = \((?P<jobs>.*?)\n\s*\)",
    report_failure,
    flags=re.S,
  )
  assert classifier is not None
  for job_id in ("no-exceptions", "windows-noexceptions"):
    assert f"      - {job_id}\n" in report_failure
  assert tuple(re.findall(r'"([a-z0-9_-]+)"', classifier.group("jobs"))) == (
    required_jobs
  )


def test_ci_failure_reporter_ignores_superseded_gate_failure():
  results = {
    "ci-gate": {"result": "failure"},
    "quality": {"result": "cancelled"},
    "dev": {"result": "success"},
  }

  assert _reportable_ci_failures(results) == ""

  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  guard = reporter.index('if [ -z "$failed" ]; then')
  api_lookup = reporter.index("actions/workflows/ci.yml/runs", guard)
  confirmed = reporter.index('if [ "$superseded" = true ]', api_lookup)
  exit_guard = reporter.index("exit 0", confirmed)
  fail_closed = reporter.index("failed=ci-gate", exit_guard)
  issue_body = reporter.index('title="CI failing on', fail_closed)
  assert guard < api_lookup < confirmed < exit_guard < fail_closed < issue_body
  assert "    permissions:\n      actions: read\n" in reporter
  assert '-f branch="$GITHUB_REF_NAME"' in reporter
  assert '-f event="$GITHUB_EVENT_NAME"' in reporter
  assert 'if [ "$GITHUB_EVENT_NAME" = push ] &&' in reporter


def test_ci_failure_reporter_confirms_newer_equivalent_run():
  runs = {
    "workflow_runs": [
      {"event": "push", "head_branch": "main", "run_number": 42},
      {"event": "push", "head_branch": "main", "run_number": 41},
    ]
  }

  assert _ci_run_is_superseded(runs, 41)
  assert not _ci_run_is_superseded(runs, 42)


def test_ci_failure_reporter_rejects_newer_unrelated_run():
  runs = {
    "workflow_runs": [
      {"event": "push", "head_branch": "other", "run_number": 44},
      {"event": "schedule", "head_branch": "main", "run_number": 43},
      {"event": "push", "head_branch": "main", "run_number": 41},
    ]
  }

  assert not _ci_run_is_superseded(runs, 42)


def test_ci_failure_reporter_rejects_newer_dispatch_with_unknown_key():
  runs = {
    "workflow_runs": [
      {
        "event": "workflow_dispatch",
        "head_branch": "main",
        "run_number": 43,
      },
    ]
  }

  # The run-list API does not expose inputs.expected_sha, so it cannot prove
  # that two manual release runs share the workflow concurrency key.
  assert not _ci_run_is_superseded(runs, 42, event="workflow_dispatch")


def test_ci_failure_reporter_keeps_timeout_without_newer_run():
  results = {
    "ci-gate": {"result": "failure"},
    "quality": {"result": "cancelled"},
  }
  runs = {
    "workflow_runs": [
      {"event": "push", "head_branch": "main", "run_number": 42},
    ]
  }

  # A cancelled required job is only a candidate for supersession. Without
  # explicit evidence of a newer equivalent run, reporting remains enabled.
  assert _reportable_ci_failures(results) == ""
  assert not _ci_run_is_superseded(runs, 42)


def test_ci_failure_reporter_keeps_real_failure_during_cancellation():
  results = {
    "ci-gate": {"result": "failure"},
    "quality": {"result": "failure"},
    "bench": {"result": "cancelled"},
  }

  assert _reportable_ci_failures(results) == "ci-gate, quality"


def test_ci_failure_reporter_keeps_gate_logic_failure():
  results = {
    "ci-gate": {"result": "failure"},
    "quality": {"result": "success"},
    "dev": {"result": "success"},
  }

  assert _reportable_ci_failures(results) == "ci-gate"


def test_ci_failure_reporter_does_not_mistake_advisory_cancellation():
  results = {
    "ci-gate": {"result": "failure"},
    "quality": {"result": "success"},
    "bench-baselines": {"result": "cancelled"},
  }

  assert _reportable_ci_failures(results) == "ci-gate"


# Jobs deliberately outside the merge gate, each with the reason it is
# advisory. `CI Gate` is one of only two required checks, so a job absent
# from both this waiver and the gate's `needs` is non-blocking by
# accident.
ADVISORY_CI_JOBS = {
  "ci-gate": "the gate itself",
  "gcc-release": "optimized GCC tier; advisory first",
  "paired-bench": "shadow mode; the section 4.3 promotion criteria are unmet",
  "bench-baselines": (
    "non-gating baseline collection after a main push; feeds change-point "
    "and publish-benchmark-history, never the merge decision"
  ),
  "change-point": "post-merge drift detection on main, not a pull-request gate",
  "publish-benchmark-history": "publishes baselines after a main push",
  "long-seed-properties": "scheduled deep sweep, far longer than a gate allows",
  "coverage": "weekly advisory gap-finder, not a threshold",
  "scheduled-sweeps": (
    "caller for the two scheduled sweeps above; release-evidence gates "
    "on its aggregate result"
  ),
  "release-linux-floors": "main/release floor; release-evidence governs RCs",
  "release-macos-floor": "main/release floor; release-evidence governs RCs",
  "release-windows-floor": "main/release floor; release-evidence governs RCs",
  "release-cmake-floor": "main/release floor; release-evidence governs RCs",
  "release-fuzz": "scheduled/release fuzz; release-evidence governs RCs",
  "release-packages": "release-only; governed by release-evidence",
  "release-portable-headers": "release-only; governed by release-evidence",
  "release-compatibility": "release-only; governed by release-evidence",
  "release-docs": "release-only; governed by release-evidence",
  "release-evidence": "release-only aggregate gate",
  "report-failure": "reports other jobs' failures; gating on it is circular",
}


def test_every_ci_job_is_gated_or_explicitly_waived():
  """Derives the job set from the workflow instead of restating it.

  The gate-integrity check used to assert against a hardcoded tuple, so
  any job added later was non-blocking by default and no test said so.
  """
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  # Jobs ci.yml calls out to are still ci.yml's jobs for this purpose:
  # moving one into a reusable workflow must not drop it out of the
  # waiver ledger, which is the exact hole this test exists to close.
  jobs = []
  for name in ("ci.yml", "scheduled-sweeps.yml"):
    text = (root / ".github" / "workflows" / name).read_text()
    body = text.split("\njobs:\n", 1)[1]
    jobs.extend(re.findall(r"^  ([a-z0-9][a-z0-9_-]*):$", body, flags=re.M))

  assert len(jobs) >= 15, jobs
  ci_gate = _job_body(workflow, "ci-gate")
  gated = set()
  for line in ci_gate.split("    needs:\n", 1)[1].split("\n"):
    entry = re.match(r"^      - ([a-z0-9][a-z0-9_-]*)$", line)
    if not entry:
      break  # first line that is not a needs item ends the block
    gated.add(entry.group(1))

  ungoverned = [
    job for job in jobs if job not in gated and job not in ADVISORY_CI_JOBS
  ]
  assert ungoverned == [], (
    f"jobs neither gated nor waived: {ungoverned}. Add them to ci-gate's "
    "needs with a result check, or to ADVISORY_CI_JOBS with a reason."
  )

  # A waiver must not silently cover a job that is in fact gated.
  contradictory = [job for job in gated if job in ADVISORY_CI_JOBS]
  assert contradictory == []

  for job in gated:
    assert f'test "${{{{ needs.{job}.result }}}}" = success' in ci_gate
    assert job in jobs, f"ci-gate needs {job}, which is not a job"

  for reason in ADVISORY_CI_JOBS.values():
    assert reason.strip()


def test_release_mode_requires_exact_identity_and_aggregates_every_gate():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  changes = _job_source(workflow, "changes")
  evidence = _job_source(workflow, "release-evidence")
  release_jobs = (
    "release-linux-floors",
    "release-macos-floor",
    "release-windows-floor",
    "release-cmake-floor",
    "release-fuzz",
    "release-packages",
    "release-portable-headers",
    "release-compatibility",
    "release-docs",
  )
  always_required = (
    "dev",
    "gcc",
    "libcxx",
    "no-exceptions",
    "hooks-backstop",
    "quality",
    "macos",
    "windows",
    "windows-noexceptions",
    "bench",
    "scheduled-sweeps",
    "ci-gate",
  ) + release_jobs

  assert "ref:" in workflow.split("workflow_dispatch:", 1)[1]
  assert "expected_version:" in workflow.split("workflow_dispatch:", 1)[1]
  assert "expected_sha:" in workflow.split("workflow_dispatch:", 1)[1]
  assert 'test "$actual_sha" = "$EXPECTED_SHA"' in changes
  assert 'test "$RELEASE_REF" = "$DISPATCH_REF"' in changes
  assert 'test "$EVENT_SHA" = "$EXPECTED_SHA"' in changes
  assert 'test "$WORKFLOW_SHA" = "$EXPECTED_SHA"' in changes
  assert 'test "$version" = "$EXPECTED_VERSION"' in changes
  sweeps = (
    root / ".github" / "workflows" / "scheduled-sweeps.yml"
  ).read_text()
  assert "ref: ${{ inputs." not in workflow
  assert "ref: ${{ inputs." not in sweeps
  # Every checkout across both files pins the tested commit. Counting
  # only ci.yml would let a checkout in the called workflow float.
  assert (
    workflow.count("ref: ${{ github.sha }}")
    + sweeps.count("ref: ${{ github.sha }}")
  ) == 28
  assert "needs.changes.outputs.release_mode == 'true'" in evidence
  for job in always_required:
    assert f"      - {job}\n" in evidence
  assert "contains(needs.*.result" not in evidence
  assert 'test "$result" = success' in evidence
  assert "            release-evidence.json\n" in evidence
  assert "            compatibility/\n" in evidence
  assert '"workflow_run_url": os.environ["WORKFLOW_RUN_URL"]' in evidence
  assert '"bundled_job_logs": observed_logs' in evidence
  assert "release-job-logs/" in evidence
  assert "release-jobs-pages.json" in evidence
  assert "gh api --allow-escape-sequences" in evidence
  assert "hashlib.sha256" in evidence
  assert '"vcpkg_commit":' in evidence
  assert '"clang_tidy": "18"' in evidence

  windows_floor = _job_body(workflow, "release-windows-floor")
  assert "    runs-on: windows-2022\n" in windows_floor
  assert "if ($null -eq $file)" in windows_floor
  assert "Select-String" in windows_floor
  assert "-Quiet" in windows_floor
  assert "if (-not $versionMatches)" in windows_floor
  assert windows_floor.count("throw ") >= 2

  for job in release_jobs[5:]:
    body = _job_body(workflow, job)
    assert "needs.changes.outputs.release_mode == 'true'" in body

  for job in release_jobs[:4]:
    body = _job_body(workflow, job)
    assert "needs.changes.outputs.code_required == 'true'" in body
    assert "github.event_name == 'schedule'" in body
    assert "github.event_name == 'workflow_dispatch'" in body

  fuzz = _job_body(workflow, "release-fuzz")
  assert "needs.changes.outputs.release_mode == 'true'" in fuzz
  assert "github.event_name == 'schedule'" in fuzz

  fuzzer = (root / "tests/fuzz/tess_world_archive_fuzzer.cc").read_text(
      encoding="utf-8"
  )
  assert "normalize_archive_envelope" in fuzzer
  assert "detail::archive_crc32" in fuzzer
  assert fuzzer.count("inspect_world_archive") == 2
  assert fuzzer.count("load_world_archive<Archive>") == 2

  compatibility = _job_body(workflow, "release-compatibility")
  assert "fetch-depth: 0" in compatibility
  assert "fetch-tags: true" in compatibility
  assert "cmake --install build/compatibility" in compatibility
  assert '-DCMAKE_PREFIX_PATH="$install_prefix"' in compatibility
  assert 'cmake -S "$snapshot/$consumer_project"' in compatibility
  assert 'cmake --build "build/compatibility/$version-consumer"' in (
      compatibility
  )
  assert 'ctest --test-dir "build/compatibility/$version-consumer"' in (
      compatibility
  )
  assert compatibility.count("--no-tests=error") == 2
  assert 'consumer_target="$(jq -r .consumer_target "$manifest")"' in (
      compatibility
  )
  assert 'archive_consumer_target="$(' in compatibility
  assert 'jq -r .archive_consumer_target "$manifest"' in compatibility
  assert '-R "^$consumer_target$"' in compatibility
  assert '-R "^$archive_consumer_target$"' in compatibility
  assert "c++ -std=c++20 -Iinclude" not in compatibility

  hooks = _job_body(workflow, "hooks-backstop")
  assert "fetch-depth: 0" in hooks
  assert "fetch-tags: true" in hooks
  assert "python tools/check_compatibility_snapshots.py" in hooks

  packages = _job_body(workflow, "release-packages")
  assert "CMAKE_CXX_COMPILER_LAUNCHER: \"\"" in packages
  assert "create . --build=missing -s compiler.cppstd=20" in packages

  portable = _job_body(workflow, "release-portable-headers")
  assert "uses: ./.github/workflows/portable-headers-release.yml" in portable

  # These jobs do not provision ccache. A command-line cache override is too
  # late for CMake's first compiler probe when the workflow-level environment
  # already names the absent launcher, so each job must shadow it explicitly.
  ccache_free_jobs = (
    "release-linux-floors",
    "release-macos-floor",
    "release-windows-floor",
    "release-cmake-floor",
    "release-fuzz",
    "release-packages",
    "release-compatibility",
    "release-docs",
  )
  for job in ccache_free_jobs:
    body = _job_body(workflow, job)
    assert '    env:\n      CMAKE_CXX_COMPILER_LAUNCHER: ""\n' in body


def test_release_macos_floor_bounds_build_parallelism():
  """The three-core hosted runner must not launch unbounded compilers."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  macos_floor = _job_body(workflow, "release-macos-floor")

  assert (
    "cmake --build build/release-macos-floor --parallel 3" in macos_floor
  )


def test_non_pr_failure_report_observes_every_runnable_job():
  """Every non-PR job failure must reach the rolling failure issue."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  body = workflow.split("\njobs:\n", 1)[1]
  jobs = set(
    re.findall(r"^  ([a-z0-9][a-z0-9_-]*):$", body, flags=re.M)
  )
  report_failure = _job_body(workflow, "report-failure")
  reported = set()
  for line in report_failure.split("    needs:\n", 1)[1].split("\n"):
    entry = re.match(r"^      - ([a-z0-9][a-z0-9_-]*)$", line)
    if not entry:
      break
    reported.add(entry.group(1))

  # paired-bench is pull-request-only, while the reporter is deliberately
  # disabled on pull requests. The reporter cannot depend on itself.
  expected_unreported = {"paired-bench", "report-failure"}
  assert jobs - reported == expected_unreported


def test_documentation_only_changes_skip_expensive_ci_fail_closed():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  expensive_jobs = (
    "dev",
    "gcc",
    "no-exceptions",
    "quality",
    "windows",
    "windows-noexceptions",
    "bench",
  )

  assert "  changes:\n    name: Classify Changes\n" in workflow
  assert "      code_required: ${{ steps.classify.outputs.code_required }}\n" in (
    workflow
  )
  assert '          fetch-depth: 0\n' in workflow
  assert '        id: classify\n' in workflow
  assert (
    '          PR_BASE_SHA: ${{ github.event.pull_request.base.sha }}\n'
    in workflow
  )
  assert '          PUSH_BASE_SHA: ${{ github.event.before }}\n' in workflow
  assert '          HEAD_SHA: ${{ github.sha }}\n' in workflow
  assert "          python3 tools/ci_changes.py\n" in workflow
  assert '          "${PR_BASE_SHA:-$PUSH_BASE_SHA}" "$HEAD_SHA"\n' in workflow
  assert '          --event "$EVENT_NAME"\n' in workflow
  assert '          >> "$GITHUB_OUTPUT"\n' in workflow
  for job_id in expensive_jobs:
    assert (
      f"  {job_id}:\n"
      "    needs: changes\n"
      "    if: ${{ needs.changes.outputs.code_required == 'true' }}\n"
      in workflow
    )

  no_exceptions = workflow.split("  no-exceptions:\n", 1)[1].split(
    "  hooks-backstop:\n", 1
  )[0]
  assert "name: Clang ASan UBSan" in no_exceptions
  assert "name: GCC Werror" in no_exceptions
  assert "tess_no_exceptions_test" in no_exceptions
  assert "tess_maintenance_contract_test" in no_exceptions
  assert "tess_chunk_maintenance_test" in no_exceptions
  assert "tess_no_exceptions_headers_verify_interface_header_sets" in (
    no_exceptions
  )
  assert "tess_no_exceptions_contract_cells" in no_exceptions
  assert "cmake --preset examples-no-exceptions" in no_exceptions
  assert "TESS_BUILD_NO_EXCEPTIONS_TESTING=ON" in no_exceptions
  assert no_exceptions.count("TESS_NO_EXCEPTIONS: 1") == 2

  windows = workflow.split("  windows:\n", 1)[1].split(
    "  windows-noexceptions:\n", 1
  )[0]
  assert "TESS_BUILD_NO_EXCEPTIONS_TESTING=ON" not in windows
  assert "Build targeted exception-free contracts" not in windows

  windows_noexceptions = workflow.split(
    "  windows-noexceptions:\n", 1
  )[1].split("  bench:\n", 1)[0]
  assert "Build targeted exception-free contracts" in windows_noexceptions
  assert "tess_no_exceptions_test" in windows_noexceptions
  assert "tess_maintenance_contract_test" in windows_noexceptions
  assert "tess_chunk_maintenance_test" in windows_noexceptions
  assert "tess_no_exceptions_headers_verify_interface_header_sets" in (
    windows_noexceptions
  )
  assert "tess_no_exceptions_contract_cells" in windows_noexceptions
  assert "-L config:noexceptions" in windows_noexceptions
  assert "TESS_BUILD_NO_EXCEPTIONS_TESTING=ON" in windows_noexceptions
  assert (
    "cmake --build build/windows-msvc --config Debug --parallel"
    in windows_noexceptions
  )
  assert (
    "ctest --test-dir build/windows-msvc -C Debug" in windows_noexceptions
  )
  assert (
    "--ctest-dir build/windows-msvc --config Debug" in windows_noexceptions
  )
  assert windows_noexceptions.count("TESS_NO_EXCEPTIONS: 1") == 2
  for target in (
    "tess_block_test",
    "tess_consumer_contract_test",
    "tess_maintenance_test",
    "tess_path_cache_test",
    "tess_phase_executor_test",
    "tess_sim_auto_exec_test",
    "tess_sim_schedule_test",
    "tess_storage_test",
    "tess_topology_test",
  ):
    assert target in windows_noexceptions

  # Tier-conditional jobs also require code_required, fail closed.
  assert (
    "  tidy-diff:\n"
    "    needs: changes\n"
    "    if: >-\n"
    "      ${{ github.event_name == 'pull_request' &&\n"
    "          needs.changes.outputs.code_required == 'true' }}\n"
    in workflow
  )
  assert (
    "  macos:\n"
    "    needs: changes\n"
    "    if: >-\n"
    "      ${{ (github.event_name == 'schedule' ||\n"
    "           github.event_name == 'workflow_dispatch') &&\n"
    "          needs.changes.outputs.code_required == 'true' }}\n"
    in workflow
  )

  assert "  hooks-backstop:\n    name: Hook Backstop Checks\n" in workflow
  assert "          tests/test_ci_changes.py\n" in workflow

  ci_gate = workflow.split("  ci-gate:\n", 1)[1]
  assert "      - changes\n" in ci_gate
  assert 'test "${{ needs.changes.result }}" = success' in ci_gate
  assert (
    'code="${{ needs.changes.outputs.code_required }}"\n' in ci_gate
  )
  assert 'test "$code" = true || test "$code" = false' in ci_gate
  for job_id in expensive_jobs:
    assert (
      f'test "${{{{ needs.{job_id}.result }}}}" = success' in ci_gate
    )
    assert (
      f'test "${{{{ needs.{job_id}.result }}}}" = skipped' in ci_gate
    )


def test_noisy_clang_tidy_runs_off_the_per_commit_workflow():
  root = Path(__file__).resolve().parents[1]
  ci_workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  advisory_workflow = (
    root / ".github" / "workflows" / "advisory.yml"
  ).read_text()

  assert "dev-clang-tidy-advisory" not in ci_workflow
  assert "  schedule:\n" in advisory_workflow
  assert "  workflow_dispatch:\n" in advisory_workflow
  assert "cmake --preset dev-clang-tidy-advisory" in advisory_workflow
  assert "cmake --build --preset dev-clang-tidy-advisory" in (
    advisory_workflow
  )


def test_required_clang_tidy_uses_bounded_parallelism():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  quality = workflow.split("  quality:\n", 1)[1].split("  macos:\n", 1)[0]

  assert (
    "      - name: Build\n"
    "        if: matrix.preset != 'dev-clang-tidy'\n"
    '        run: cmake --build --preset "${{ matrix.preset }}"\n'
    in quality
  )
  assert "      - name: Build clang-tidy with bounded parallelism\n" in quality
  assert "        if: matrix.preset == 'dev-clang-tidy'\n" in quality
  assert (
    '        run: cmake --build --preset "${{ matrix.preset }}" '
    "--parallel 4\n" in quality
  )


def test_required_clang_tidy_uses_an_explicit_major_version():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  quality = workflow.split("  quality:\n", 1)[1].split("  macos:\n", 1)[0]
  tidy_diff = workflow.split("  tidy-diff:\n", 1)[1].split(
    "  macos:\n", 1
  )[0]

  assert "clang-tidy-18 --version" in quality
  assert "LLVM version 18" in quality
  assert "-DTESS_CLANG_TIDY_EXE=clang-tidy-18" in quality
  assert "clang-tidy-18 --version" in tidy_diff
  assert "LLVM version 18" in tidy_diff
  assert "--clang-tidy clang-tidy-18" in tidy_diff

  # The runner image supplies this exact major. Keep explicit checks in every
  # consumer so image drift fails rather than silently changing the analysis.
  advisory = (root / ".github" / "workflows" / "advisory.yml").read_text()
  assert "clang-tidy-18 --version" in advisory
  assert "LLVM version 18" in advisory
  assert "-DTESS_CLANG_TIDY_EXE=clang-tidy-18" in advisory


def test_diff_clang_tidy_timeout_covers_a_large_public_surface_change():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  tidy_diff = _job_body(workflow, "tidy-diff")

  assert "    timeout-minutes: 30\n" in tidy_diff


def test_non_gating_benchmark_baselines_run_only_on_main():
  """Baselines live in their own main-push-only job, outside the gate.

  They used to be trailing steps of the gates job, where their
  ~27-minute run pushed it past the 45-minute ceiling on every full
  main push — cancelling CI Gate while the threshold gates themselves
  were green. The job-level guard replaces the per-step guards.
  """
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  baselines = _job_body(workflow, "bench-baselines")
  bench = _job_body(workflow, "bench")
  moved_steps = (
    "Collect non-gating benchmark baselines",
    "Write benchmark artifact metadata",
    "Upload benchmark baseline artifact",
  )

  # Anchored: the guard must be the JOB-level if, not a comment or a
  # step condition.
  job_guard = (
    "    if: >-\n"
    "      ${{ github.event_name == 'push' &&\n"
    "          github.ref == 'refs/heads/main' &&\n"
    "          needs.changes.outputs.code_required == 'true' }}\n"
  )
  assert job_guard in baselines
  assert "    needs: changes\n" in baselines
  for name in moved_steps:
    assert f"      - name: {name}\n" in baselines
    assert f"      - name: {name}\n" not in bench

  thresholds = bench.split("      - name: Benchmark thresholds\n", 1)[1]
  assert thresholds.startswith(
    "        if: github.event_name == 'schedule' || "
    "github.event_name == 'workflow_dispatch'\n"
  )


def test_baseline_overruns_conclude_as_failures_report_files_them():
  """A job-ceiling kill concludes `cancelled` — indistinguishable from a
  benign concurrency supersede, and invisible to report-failure, which
  matches only `failure`. The step-level timeouts are what convert an
  overrun into a reportable failure, so they must cover every long step
  and sum below the job ceiling; report-failure must observe the job.
  """
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  baselines = _job_body(workflow, "bench-baselines")

  assert "    timeout-minutes: 75\n" in baselines
  build = baselines.split("      - name: Build\n", 1)[1]
  assert build.startswith("        timeout-minutes: 30\n")
  collect = baselines.split(
    "      - name: Collect non-gating benchmark baselines\n", 1
  )[1]
  assert collect.startswith("        timeout-minutes: 35\n")
  # 30 + 35 + setup fits under 75: the ceiling is a backstop that never
  # fires first.
  assert 30 + 35 < 75

  report_failure = _job_body(workflow, "report-failure")
  assert "      - bench-baselines\n" in report_failure


def test_baseline_artifact_wiring_survives_the_job_split():
  """Both consumers must wait on bench-baselines (not the gates job),
  the publisher must gate on its success, and the artifact name must
  match between the one upload and both downloads."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  baselines = _job_body(workflow, "bench-baselines")
  change_point = _job_source(workflow, "change-point")
  publisher = _job_body(workflow, "publish-benchmark-history")

  assert "    needs: bench-baselines\n" in change_point
  assert "    needs: bench-baselines\n" in publisher
  assert "needs.bench-baselines.result == 'success' }}" in publisher

  artifact = "benchmark-baselines-${{ github.run_id }}"
  assert f"          name: {artifact}\n" in baselines
  assert f"          name: {artifact}\n" in publisher
  # change-point lists artifacts by prefix instead of exact name.
  assert 'startswith("benchmark-baselines-")' in change_point


def test_pages_build_has_only_the_permissions_needed_to_configure_pages():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "pages.yml").read_text()
  build_job = workflow.split("  build:\n", 1)[1].split("  deploy:\n", 1)[0]

  assert "    permissions:\n      contents: read\n      pages: read\n" in build_job
  assert "      id-token: write" not in build_job


def test_pages_build_publishes_warning_clean_public_doxygen_api():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "pages.yml").read_text()
  build_job = workflow.split("  build:\n", 1)[1].split(
    "  deploy:\n", 1
  )[0]
  cmake = (root / "CMakeLists.txt").read_text()
  mkdocs = (root / "mkdocs.yml").read_text()

  configure = "cmake -S . -B build/docs-api"
  build = "cmake --build build/docs-api --target tess_docs"
  stamp = 'python3 "$PUBLICATION_TOOL" stamp-doxygen'
  check_label = 'python3 "$PUBLICATION_TOOL" check-doxygen-label'
  publish = "cp -R build/docs-api/docs/html build/site/api"
  link_check = (
    "python3 build/publication/tools/check_docs_links.py build/site"
  )

  assert "DOXYGEN_VERSION: 1.17.0" in workflow
  assert (
    "75419ef4f446fc1c24ef12514b574e66"
    "e898ee6f527c6ae2ad84f91a905823c2" in workflow
  )
  assert "sha256sum --check --strict" in workflow
  assert "-DTESS_BUILD_DOCS=ON" in workflow
  assert configure in workflow
  assert build in workflow
  assert publish in workflow
  assert workflow.index(configure) < workflow.index(build)
  assert workflow.index(configure) < workflow.index(stamp)
  assert workflow.index(stamp) < workflow.index(build)
  assert workflow.index(build) < workflow.index(check_label)
  assert workflow.index(build) < workflow.index(publish)
  assert workflow.index(publish) < workflow.index(link_check)
  assert workflow.index(publish) < workflow.index("Upload Pages artifact")
  assert (
    "--ignore-missing-anchor api/functions_vars.html#index_b" in workflow
  )
  assert (
    "--ignore-missing-anchor api/functions_vars.html#index_m" in workflow
  )
  assert (
    "--ignore-missing-anchor api/functions_vars.html#index_n" in workflow
  )
  assert (
    "--ignore-missing-anchor api/functions_func_~.html#index_~" in workflow
  )
  assert "api/functions_func.html#index_~" not in workflow
  assert (
    "--ignore-missing-anchor api/functions_~.html#index_~" in workflow
  )
  assert "set(DOXYGEN_WARN_AS_ERROR FAIL_ON_WARNINGS)" in cmake
  assert "set(DOXYGEN_WARN_IF_UNDOCUMENTED NO)" in cmake
  assert 'set(DOXYGEN_PROJECT_NUMBER "${TESS_DOC_VERSION_LABEL}")' in cmake
  assert '-DTESS_DOC_VERSION_LABEL="$SELECTED_VERSION_LABEL"' in workflow
  assert "path: build/publication" in build_job
  assert stamp in build_job
  assert "build/docs-api/Doxyfile.tess_docs" in build_job
  assert check_label in build_job
  assert "build/docs-api/docs/html/index.html" in build_job
  assert '"tess::detail::*"' in cmake
  assert "API reference: https://tess.owx.dev/api/" in mkdocs


def test_pages_publication_serializes_and_checks_the_uploaded_tree():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "pages.yml").read_text()

  assert "&& github.ref || github.run_id" in workflow
  assert "group: pages-${{ github.ref }}" not in workflow
  wait = "python3 tools/wait_for_publish_turn.py"
  assert "name: built-documentation" in workflow
  assert "publish_tag:" in workflow
  assert "publish_version:" not in workflow
  assert "python3 tools/publish_docs_root.py select" in workflow
  assert "ref: ${{ needs.select.outputs.source_ref || github.sha }}" in workflow
  publish_job = workflow.split("  publish:\n", 1)[1].split(
    "  deploy:\n", 1
  )[0]
  assert "path: build/source" in publish_job
  assert "working-directory: build/source" in publish_job
  assert 'PUBLICATION_TOOL="$GITHUB_WORKSPACE/tools/publish_docs_root.py"' in (
    publish_job
  )
  assert 'export PATH="$GITHUB_WORKSPACE/.venv-docs/bin:$PATH"' in publish_job
  assert 'export PATH="$PWD/.venv-docs/bin:$PATH"' not in publish_job
  assert 'python3 "$PUBLICATION_TOOL" normalize-versions build/pages' in (
    publish_job
  )
  assert "path: build/source/build/pages" in workflow
  assert "mike deploy --update-aliases \\\n" in workflow
  assert '--title "$TITLE"' in workflow
  # Generated-page finalization must run before the link check and the
  # artifact upload, on every build: located later, a wrong hook point
  # or an unclassified page shape would only fail after merge.
  finalize = "build/publication/tools/finalize_generated_pages.py"
  link_check = "build/publication/tools/check_docs_links.py"
  assert finalize in workflow
  assert workflow.index("cp -R build/docs-api/docs/html build/site/api") < (
    workflow.index(finalize)
  )
  assert workflow.index(finalize) < workflow.index(link_check)
  sync = (
    'python3 "$PUBLICATION_TOOL" sync \\\n'
    '            build/pages "${root_args[@]}"'
  )
  prepare = 'python3 "$PUBLICATION_TOOL" prepare-artifact build/pages'
  check = 'python3 "$PUBLICATION_TOOL" check build/pages'
  normalize = 'python3 "$PUBLICATION_TOOL" normalize-versions build/pages'
  push = "git -C build/pages push origin HEAD:gh-pages"
  upload = "- name: Upload Pages artifact"
  assert wait in workflow
  assert sync in workflow
  assert normalize in workflow
  assert prepare in workflow
  assert check in workflow
  assert push in workflow
  assert workflow.index(wait) < workflow.index("mike deploy --update-aliases")
  assert workflow.index("mike deploy --update-aliases") < workflow.index(
    normalize
  )
  assert workflow.index(normalize) < workflow.index(sync)
  assert workflow.index(sync) < workflow.index(prepare)
  assert workflow.index(prepare) < workflow.index(check)
  assert workflow.index(check) < workflow.index(push)
  assert workflow.index(push) < workflow.index(upload)
  # The storage commit must precede artifact preparation: prepare now
  # DELETES per-tree sitemaps, llms.txt, and nested robots.txt and
  # rewrites frozen-tree metadata for the served artifact only. Staged
  # after preparation, those deletions would silently persist to
  # gh-pages, and the next root assembly would lose its inputs.
  commit = '"docs: assemble stable root publication"'
  assert commit in workflow
  assert workflow.index(commit) < workflow.index(prepare)
  assert "cp docs/robots.txt build/pages/robots.txt" not in workflow
  assert "mike deploy --push" not in workflow
  assert "mike set-default" not in workflow


def test_workflows_use_only_github_owned_sha_pinned_actions():
  root = Path(__file__).resolve().parents[1]
  action_re = re.compile(r"^\s*uses:\s+([^\s@]+)@([^\s#]+)", re.MULTILINE)
  actionless = set()

  for workflow_path in sorted((root / ".github" / "workflows").glob("*.yml")):
    workflow = workflow_path.read_text(encoding="utf-8")
    actions = action_re.findall(workflow)
    if not actions:
      actionless.add(workflow_path.name)
    for action, revision in actions:
      assert action.startswith("actions/"), (
        f"{workflow_path.name} uses non-GitHub action {action}"
      )
      assert re.fullmatch(r"[0-9a-f]{40}", revision), (
        f"{workflow_path.name} does not SHA-pin {action}"
      )
  assert actionless == {"ci-failure-recovery.yml"}


def _ccache_namespaces() -> dict[str, list[str]]:
  """Every ccache cache namespace declared across the workflows.

  Returns {workflow_path: [namespace, ...]}, where a namespace is the
  cache-key prefix with the per-run discriminator removed. Parsed as
  text because the repository carries no YAML dependency.
  """
  root = Path(__file__).resolve().parents[1]
  presets = _configure_preset_names(root)
  discriminator_re = re.compile(r"\$\{\{ github\.\w+ \}\}$")
  found: dict[str, list[str]] = {}

  for path in sorted((root / ".github" / "workflows").glob("*.yml")):
    text = path.read_text()
    names: list[str] = []
    keys_seen = 0
    for raw_line in text.splitlines():
      line = raw_line.strip()
      if line.startswith("key: ccache-"):
        keys_seen += 1
        namespace = discriminator_re.sub("", line[len("key: ") :])
      elif line.startswith("restore-keys: ccache-"):
        namespace = line[len("restore-keys: ") :]
      elif line.startswith("ccache-"):
        namespace = line  # entry in a block-style restore-keys list
      elif line.startswith("cache_fallback: ccache-"):
        # A matrix-supplied fallback namespace. It reaches restore-keys
        # through an expression, so it would otherwise be invisible here.
        namespace = line[len("cache_fallback: ") :]
      else:
        continue
      # A matrix key is a template. Expand it over every configure preset
      # so the sibling namespaces it really produces -- ccache-dev-asan--,
      # ccache-dev-cppcheck-- and the rest -- are the values compared.
      # Expanding over all presets is a superset of what any matrix can
      # select, so disjointness here implies disjointness in practice.
      if "${{ matrix.preset }}" in namespace:
        names.extend(
          namespace.replace("${{ matrix.preset }}", preset)
          for preset in presets
        )
      else:
        names.append(namespace)

    # Fail closed: a cache step whose key this parser cannot read would
    # otherwise be silently skipped, which is how the first version of
    # this helper missed every matrix key it was written to cover.
    cache_steps = text.count("path: .ccache")
    assert keys_seen == cache_steps, (
      f"{path.name}: parsed {keys_seen} ccache keys but found "
      f"{cache_steps} ccache cache steps"
    )
    if names:
      found[path.name] = names
  return found


def _configure_preset_names(root: Path) -> list[str]:
  presets = json.loads((root / "CMakePresets.json").read_text())
  names = [
    preset["name"]
    for group in ("configurePresets", "buildPresets", "testPresets")
    for preset in presets.get(group, [])
  ]
  assert names
  return sorted(set(names))


def test_no_preset_name_contains_the_namespace_terminator():
  """The premise the terminator relies on.

  `--` separates a ccache namespace from its discriminator. That only
  keeps namespaces disjoint while no preset name can contain `--`.
  """
  root = Path(__file__).resolve().parents[1]
  names = _configure_preset_names(root)

  assert names, "no presets parsed; the premise below would be vacuous"
  offenders = [name for name in names if "--" in name]
  assert offenders == []


def test_every_ccache_namespace_is_terminated():
  """Restore keys match by prefix, so namespaces must not nest.

  `restore-keys: ccache-dev-` also matches `ccache-dev-asan-*` and
  `ccache-dev-cppcheck-*`, so the dev job restored a sanitizer preset's
  objects and rebuilt cold. Terminating every namespace with `--` makes
  the prefix relation impossible, given the preset premise above.
  """
  namespaces = _ccache_namespaces()

  assert namespaces, "no ccache cache steps found; the parser is stale"
  for workflow, names in namespaces.items():
    for name in names:
      assert name.endswith("--"), (workflow, name)


def test_no_ccache_namespace_is_a_prefix_of_another():
  """Checks the outcome directly, not merely the `--` convention.

  The terminator is the mechanism; disjointness is the property it buys,
  and this still holds if a namespace ever adopts another separator.
  """
  namespaces = _ccache_namespaces()
  every = sorted({name for names in namespaces.values() for name in names})

  nested = [
    (outer, inner)
    for outer in every
    for inner in every
    if outer != inner and inner.startswith(outer)
  ]

  assert nested == []


def test_every_ccache_workflow_caps_its_cache_size():
  """Each workflow must cap its own ccache.

  Workflow-level `env` does not cross workflow boundaries, so the cap in
  ci.yml leaves the schedule-only advisory build and the dispatch-only
  paired build on ccache's 5 GiB default -- against a 10 GB repository
  quota that every run already evicts into.
  """
  root = Path(__file__).resolve().parents[1]
  uncapped = []
  for path in sorted((root / ".github" / "workflows").glob("*.yml")):
    text = path.read_text()
    if "path: .ccache" not in text:
      continue
    if "CCACHE_MAXSIZE:" not in text:
      uncapped.append(path.name)

  assert uncapped == []


def test_every_workflow_job_declares_a_timeout():
  """A job without one inherits GitHub's 360-minute default.

  That default is charged at the runner's multiplier -- two on Windows,
  ten on macOS -- so a single hung job is expensive. Checking the class
  rather than the jobs that happened to lack one at the time.
  """
  root = Path(__file__).resolve().parents[1]
  missing = []
  for path in sorted((root / ".github" / "workflows").glob("*.yml")):
    body = path.read_text().split("\njobs:\n", 1)[1]
    # Split on top-level job keys and check each block for a timeout.
    blocks = re.split(r"^  ([a-z0-9][a-z0-9_-]*):$", body, flags=re.M)
    for name, block in zip(blocks[1::2], blocks[2::2]):
      # GitHub forbids timeout-minutes on a reusable-workflow caller job.
      # Its called workflow remains in this scan, so each executable job
      # inside that workflow must still declare its own timeout.
      if "\n    uses:" in block:
        continue
      if "timeout-minutes:" not in block:
        missing.append(f"{path.name}:{name}")

  assert missing == []


def test_cache_fallbacks_are_compiler_matched():
  """A fallback from a different compiler cannot hit.

  ccache keys on compiler identity, so borrowing the Clang `quality`
  cache for the GCC exception-free cell would download a large
  irrelevant cache and re-save it -- strictly worse than no fallback.
  Each cell's fallback must name a namespace built by its own compiler.
  """
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  block = workflow.split("  no-exceptions:\n", 1)[1].split("\n    env:", 1)[0]

  cells = re.findall(
    r"- name: [^\n]*\n\s+cc: (\S+)\n(?:\s+\S+: [^\n]*\n)*?"
    r"\s+cache_fallback: (\S+)",
    block,
  )

  assert len(cells) == 2, cells
  # ccache-gcc-- is written by the gcc job (CC=gcc); every other namespace
  # in this workflow is written by a Clang job.
  for compiler, fallback in cells:
    if compiler == "gcc":
      assert fallback == "ccache-gcc--", (compiler, fallback)
    else:
      assert fallback != "ccache-gcc--", (compiler, fallback)
