"""Lexical policy, index selection and ratchet checks."""

import json
from pathlib import Path
import subprocess
import sys

import pytest

from git_hooks_test_support import isolate_git_repository_environment  # noqa: F401
import check_node_containers as nodes
import git_hooks as hooks

TOOLS = Path(__file__).resolve().parents[1] / "tools"


@pytest.mark.parametrize("source", [
  "std::map<int, int> m;",
  "::std::multimap <int, int> m;",
  "std::set\n<int> keys;",
  "using std::multiset;",
  "std::map m{std::pair{1, 2}};",
  "std::pmr::map<int, int> m;",
  "using ::std :: pmr :: multiset;",
  "std::pmr::set<int> s;",
  "std::pmr::multimap<int, int> m;",
  "/* unrelated */ ::std::set s{1};",
  'auto x = R"tag(//)tag"; std::map m{};',
  "// one comment\\\nstd::map m{};\nstd::set s{1};",
  "std /* gap */ ::\nset<int> s;",
  "#include <map>",
  "# include /* gap */ <set>",
  "std::set<int> s; // node-container-ok:   ",
  "std::set<int> s; // node-container-ok: .",
  "std::map m{}; /* node-container-ok: ordered reference */",
  "std::set<int> s; // no-node-container-ok: ordered reference",
  "std::set<int> s; // not node-container-ok: ordered reference",
  '// node-container-ok: prior line\nstd::set s{1};',
  'std::map m{}; auto s = "// node-container-ok: fake";',
  "auto n = 1'000; std::map m{};",
  "auto n = 1'000; std::map m{}; auto c = 'x';",
  "// one comment\\\r\nstd::map m{};\r\nstd::set s{1};",
  'auto s = LR"a-long-delim(")a-long-delim"; std::map m{};',
])
def test_rejected(source):
  assert len(nodes.scan(source)) == 1


@pytest.mark.parametrize("source", [
  "// one comment\\\nstd::map m{};",
  "std::unordered_map<int, int> m; std::unordered_multiset<int> s;",
  "std::unordered_set<int> s; std::unordered_multimap<int, int> m;",
  "std::map_foo(); my::map m; mystd::set s; std::setprecision(1);",
  "#include <unordered_map>\n#include <unordered_set>",
  "// std::map\n/* std::set\n#include <map>\n*/",
  r'''auto text = "\"std::map //"; char c = '"';''',
  '''auto text = u8R"tag(" std::map )"\n#include <set>\n)tag";''',
  'auto s = R"(std::set)";',
  "/* never closed\nstd::map m{};",
  "std::set<int> s; // node-container-ok: ordered reference",
  "std::pmr::map m{}; //node-container-ok: ordered reference",
  "#include <set>  // node-container-ok: ordered reference",
])
def test_ignored(source):
  assert not nodes.scan(source)


def test_exception_is_local_and_include_needs_its_own():
  source = """#include <map>
std::map<int, int> m; // node-container-ok: ordered reference
// node-container-ok: ordered reference \\
   std::map in the same comment
std::set<int> s;
auto x = R"(// node-container-ok: fake)"; std::set<int> t;
"""
  assert [line for line, _ in nodes.scan(source)] == [1, 5, 6]


@pytest.fixture
def repo(tmp_path, monkeypatch):
  monkeypatch.chdir(tmp_path)
  subprocess.run(["git", "init", "-q"], check=True)
  return tmp_path


def stage(path, source):
  path.write_text(source, encoding="utf-8")
  subprocess.run(["git", "add", "--", path], check=True)


def run(script, *args):
  return subprocess.run(
    [sys.executable, TOOLS / script, *args],
    text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
  )


@pytest.mark.parametrize("suffix", [".cc", ".h", ".h.in", ".cpp", ".hpp", ".inc"])
def test_staged_index_and_tracked_ci(repo, suffix):
  path = repo / ("bad name" + suffix)
  stage(path, "// first\nstd::set<int> s;\n")
  path.write_text("// unstaged fix\n")
  for mode in ("pre-commit", "ci"):
    result = run("git_hooks.py", mode)
    assert result.returncode == 1, result.stdout
    assert f"{path.name}:2" in result.stdout
    assert "std::set" in result.stdout
    assert "sorted vector" in result.stdout
    assert "unordered" in result.stdout
    assert "dense table" in result.stdout


def test_staged_subset_and_unstaged_regression(repo):
  stage(repo / "old.cc", "#include <map>\n")
  # Put the violation in HEAD without installing any hooks in the fixture.
  tree = subprocess.check_output(["git", "write-tree"], text=True).strip()
  commit = subprocess.check_output([
    "git", "-c", "user.name=fixture", "-c", "user.email=fixture",
    "commit-tree", tree, "-m", "fixture",
  ], text=True).strip()
  subprocess.run(["git", "update-ref", "HEAD", commit], check=True)
  stage(repo / "new.h", "// clean\n")
  (repo / "new.h").write_text("std::map m{};\n")
  stage(repo / "notes.md", "#include <set>\n")
  assert run("check_node_containers.py", "--staged").returncode == 0
  result = run("git_hooks.py", "ci")
  assert result.returncode == 1
  assert "old.cc:1" in result.stdout
  assert "new.h" not in result.stdout
  stage(repo / "new.h", "std::map m{};\n")
  result = run("git_hooks.py", "pre-commit")
  assert result.returncode == 1
  assert "new.h:1" in result.stdout
  assert "old.cc" not in result.stdout


def test_ratchet(repo):
  baseline = repo / "counts.json"
  original = {"a.cc": 2, "gone.h": 1, "z.h": 3}
  baseline.write_text(json.dumps(original))
  args = ("check_node_containers.py", "--baseline", baseline)
  stage(repo / "z.h", "#include <map>\n")
  stage(repo / "a.cc", "using std::map; using std::set;\n")
  result = run(*args)
  assert result.returncode == 0, result.stdout
  assert "a.cc" not in result.stdout
  assert "z.h" in result.stdout and "3 -> 1" in result.stdout
  assert "gone.h" in result.stdout and "1 -> 0" in result.stdout
  assert json.loads(baseline.read_text()) == original
  assert run(*args, "--staged", "--update").returncode != 0
  assert run("check_node_containers.py", "--update").returncode != 0
  assert json.loads(baseline.read_text()) == original
  assert run(*args, "--update").returncode == 0
  assert list(json.loads(baseline.read_text()).items()) == [
    ("a.cc", 2), ("z.h", 1),
  ]


@pytest.mark.parametrize("path", ["new.cc", "old.cc"])
def test_cannot_add_or_raise(repo, path):
  baseline = repo / "counts.json"
  baseline.write_text('{"old.cc": 1}')
  stage(repo / path, "std::set a{1}; std::set b{2};\n")
  for option in ([], ["--update"]):
    result = run("check_node_containers.py", "--baseline", baseline, *option)
    assert result.returncode == 1
    assert f"{path}:1" in result.stdout
    limit = 1 if path == "old.cc" else 0
    assert f"{path}: 2 node containers, limit {limit}" in result.stdout
    assert json.loads(baseline.read_text()) == {"old.cc": 1}


@pytest.mark.parametrize("invalid", [
  "[]", '{"bad.h": -1}', '{"bad.h": true}', '{"a.h": 1, "a.h": 9}',
])
def test_invalid_baseline_is_never_rewritten(repo, invalid):
  baseline = repo / "counts.json"
  baseline.write_text(invalid)
  result = run("check_node_containers.py", "--baseline", baseline, "--update")
  assert result.returncode == 1
  assert baseline.read_text() == invalid


def test_partial_directory_cannot_remove_entries(repo, monkeypatch):
  baseline = repo / "counts.json"
  baseline.write_text('{"old.h": 1}')
  stage(repo / "old.h", "std::set s{1};\n")
  (repo / "subdir").mkdir()
  monkeypatch.chdir(repo / "subdir")
  result = run("check_node_containers.py", "--baseline", baseline, "--update")
  assert result.returncode != 0
  assert json.loads(baseline.read_text()) == {"old.h": 1}


def test_create_baseline_once_from_whole_index(repo):
  baseline = repo / "counts.json"
  stage(repo / "z.h", "#include <map>\nstd::map<int, int> m;\n")
  stage(repo / "a.cc", "std::set s{1};\n")
  stage(repo / "clean.h", "#include <set>  // node-container-ok: reference\n")
  (repo / "a.cc").write_text("// unstaged change\n")
  args = ("check_node_containers.py", "--create-baseline", baseline)
  for option in (["--staged"], ["--update"], ["--baseline", baseline]):
    assert run(*args, *option).returncode != 0
    assert not baseline.exists()
  result = run(*args)
  assert result.returncode == 0, result.stdout
  original = baseline.read_text()
  assert list(json.loads(original).items()) == [("a.cc", 1), ("z.h", 2)]
  stage(repo / "new.cc", "std::multiset s{1};\n")
  assert run(*args).returncode != 0
  assert baseline.read_text() == original


def test_staged_limits_ignore_unstaged_increase(repo):
  baseline = repo / "counts.json"
  stage(baseline, '{"old.h": 1}\n')
  stage(repo / "old.h", "std::set s{1};\n")
  args = ("check_node_containers.py", "--baseline", baseline, "--staged")
  assert run(*args).returncode == 0
  baseline.write_text('{"old.h": 2}')
  stage(repo / "old.h", "#include <set>\nstd::set s{1};\n")
  result = run(*args)
  assert result.returncode == 1
  assert "old.h:2" in result.stdout


def test_staged_rename_is_scanned(repo):
  stage(repo / "old.cc", "std::set<int> s;\n" + "// filler\n" * 20)
  tree = subprocess.check_output(["git", "write-tree"], text=True).strip()
  commit = subprocess.check_output([
    "git", "-c", "user.name=fixture", "-c", "user.email=fixture",
    "commit-tree", tree, "-m", "fixture",
  ], text=True).strip()
  subprocess.run(["git", "update-ref", "HEAD", commit], check=True)
  subprocess.run(["git", "mv", "old.cc", "new.cc"], check=True)
  subprocess.run(["git", "config", "diff.renames", "true"], check=True)
  result = run("check_node_containers.py", "--staged")
  assert result.returncode == 1
  assert "new.cc:1" in result.stdout


def test_unmerged_entry_fails_closed(repo):
  blob = subprocess.check_output(
    ["git", "hash-object", "-w", "--stdin"], input=b"// clean\n",
  ).decode().strip()
  subprocess.run(
    ["git", "update-index", "--index-info"], check=True,
    input=f"100644 {blob} 2\ta.cc\n".encode(),
  )
  result = run("check_node_containers.py")
  assert result.returncode == 1
  assert "unmerged" in result.stdout


def test_documented_exception_survives_the_formatter(tmp_path):
  tool = hooks.clang_format_binary()
  if tool is None:
    pytest.skip("clang-format is not installed")
  comment = "// node-container-ok: reference benchmark measures tree insertion"
  style = (TOOLS.parent / "docs/style.md").read_text(encoding="utf-8")
  assert f"std::map<  {comment}" in style
  source = f"""std::map<  {comment}
    int, int>
    counts;
"""
  formatted = subprocess.run(
    [tool, "--style=file", f"--assume-filename={TOOLS.parent / 'tests/x.cc'}"],
    input=source, text=True, stdout=subprocess.PIPE, check=True,
  ).stdout
  assert "node-container-ok" in formatted
  assert nodes.scan(formatted) == []
