#!/usr/bin/env python3
"""Git hook runner for tess."""

from __future__ import annotations

import argparse
import io
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Iterable, Sequence


REPO_ROOT = Path(
  subprocess.check_output(
    ["git", "rev-parse", "--show-toplevel"],
    text=True,
  ).strip()
)
SCRIPT_PATH = Path(__file__).resolve()
DEV_REQUIREMENTS = REPO_ROOT / "requirements-dev.txt"
HOOK_NAMES = ("pre-commit", "commit-msg", "pre-push")
CPP_EXTENSIONS = {".c", ".cc", ".cpp", ".h", ".hpp"}
PRIVATE_PATTERNS = (
  re.compile(rb"link" + rb"edin\.com/in", re.IGNORECASE),
  re.compile(rb"/" + rb"Users/"),
  re.compile(rb"/" + rb"private/"),
  re.compile(rb"/" + rb"root/"),
  re.compile(rb"/" + rb"Volumes/"),
  re.compile(rb"/home/[A-Za-z0-9._-]+/"),
  re.compile(rb"(?<![A-Za-z0-9])[A-Za-z]:[\\/]"),
  re.compile(
    rb"(?<![A-Za-z0-9_.\\-])"
    rb"\\\\[A-Za-z0-9][A-Za-z0-9._-]*"
    rb"\\[A-Za-z0-9$][A-Za-z0-9$._-]*"
  ),
  re.compile(rb"BEGIN (RSA |DSA |EC |OPENSSH |PGP )?" + rb"PRIVATE KEY"),
  re.compile(rb"\bAWS_(ACCESS_KEY_ID|SECRET_ACCESS_KEY|SESSION_TOKEN)\s*="),
  re.compile(rb"\b(?:AKIA|ASIA)[A-Z0-9]{16}\b"),
  re.compile(rb"\bGITHUB_TOKEN\s*="),
  re.compile(rb"\bgithub_pat_[A-Za-z0-9_]+"),
  re.compile(rb"\bgh[pousr]_[A-Za-z0-9]{20,}"),
  re.compile(rb"\bsk-[A-Za-z0-9]{20,}"),
  re.compile(rb"\bsk-" + rb"proj-[A-Za-z0-9_-]{20,}"),
  re.compile(rb"\bgl" + rb"pat-[A-Za-z0-9_-]{20,}"),
  re.compile(rb"\bxox" + rb"b-[A-Za-z0-9-]{20,}"),
  re.compile(rb"\bsk_" + rb"live_[A-Za-z0-9]{20,}"),
  re.compile(
    rb"\b[A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,}\b",
    re.IGNORECASE,
  ),
  re.compile(
    rb"(?<!\d)(?:\+?1[-.\s]?)?\(?\d{3}\)?[-.\s]"
    rb"\d{3}[-.\s]\d{4}(?!\d)"
  ),
  re.compile(
    rb"\b(password|passwd|secret|api[_-]?key|credential)\b\s*[:=]",
    re.IGNORECASE,
  ),
)


# Network addresses and further token families. Kept apart from
# PRIVATE_PATTERNS so each table has its own fixture list; both are in
# the default deny set. A pattern is admitted here only when the tracked
# tree has no match for it, which tests/test_git_hooks_patterns.py
# enforces.
#
# Coverage limits, stated rather than implied:
# - IPv4 octets are validated. 192.168/16 and 172.16/12 match anywhere;
#   10/8 matches only with a port, a CIDR length, or after `//` or `@`,
#   because a bare four-part `10.x.y.z` is as often a version number.
# - IPv6 literals (including fc00::/7 and fe80::/10) are not covered.
# - Hostname suffixes must end the name: `host.local.example.com` is a
#   public name, not a `.local` host. A bare `.local` (C++ member
#   access) and `.internal` (the documented cloud metadata host) are
#   not covered, nor are `/tmp/` paths, which build recipes use.
# - `file:` matches only a URI with a path, not a mention of the scheme.
_OCTET = rb"(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)"
_IP_START = rb"(?<![\d.])"
_IP_END = rb"(?!\.?\d)"
_HOST_END = rb"(?![A-Za-z0-9_-]|\.[A-Za-z0-9])"
_TEN_NET = (
  rb"1" + rb"0\." + _OCTET + rb"\." + _OCTET + rb"\." + _OCTET
)
LEAK_PATTERNS = (
  re.compile(
    _IP_START + rb"19" + rb"2\.168\." + _OCTET + rb"\." + _OCTET + _IP_END
  ),
  re.compile(
    _IP_START + _TEN_NET + rb"(?=:\d|/\d)|(?:(?<=//)|(?<=@))"
    + _TEN_NET + _IP_END
  ),
  re.compile(
    _IP_START + rb"17" + rb"2\.(?:1[6-9]|2\d|3[01])\." + _OCTET + rb"\."
    + _OCTET + _IP_END
  ),
  re.compile(rb"\b[A-Za-z0-9-]+\.la" + rb"n" + _HOST_END, re.IGNORECASE),
  re.compile(
    rb"\b[A-Za-z0-9-]+\.home\.ar" + rb"pa" + _HOST_END, re.IGNORECASE
  ),
  re.compile(
    rb"\b[A-Za-z0-9-]+\.ts\.ne" + rb"t" + _HOST_END, re.IGNORECASE
  ),
  re.compile(
    rb"(?:(?<=//)|(?<=@))[A-Za-z0-9.-]+\.loc" + rb"al" + _HOST_END,
    re.IGNORECASE,
  ),
  re.compile(rb"\bAI" + rb"za[0-9A-Za-z_-]{35}(?![0-9A-Za-z_-])"),
  re.compile(
    rb"\bey" + rb"J[A-Za-z0-9_-]{10,}\.ey" + rb"J[A-Za-z0-9_-]{10,}"
    rb"\.[A-Za-z0-9_-]{10,}"
  ),
  re.compile(
    rb"hooks\.sl" + rb"ack\.com/services/T[A-Z0-9]+/B[A-Z0-9]+/"
    rb"[A-Za-z0-9]+"
  ),
  re.compile(
    rb"discord(?:app)?\.com/api/(?:v\d+/)?web" + rb"hooks/\d+/"
    rb"[A-Za-z0-9_-]+"
  ),
  re.compile(rb"\bnp" + rb"m_[A-Za-z0-9]{36}(?![A-Za-z0-9])"),
  re.compile(rb"\bpy" + rb"pi-AgE[A-Za-z0-9_-]{20,}"),
  re.compile(rb"\b(?:Account|SharedAccess)" + rb"Key=[A-Za-z0-9+/]{20,}"),
  re.compile(rb"/var/fol" + rb"ders/"),
  re.compile(rb"\bfi" + rb"le://(?:localhost)?/[^\s'\"`<>()\[\]]+"),
)


def repository_common_git_path(
  name: str,
  *,
  git_output: Callable[..., str] = subprocess.check_output,
) -> Path:
  """Resolve untracked repository policy shared by every linked worktree."""
  raw = git_output(
    ["git", "rev-parse", "--git-common-dir"],
    cwd=REPO_ROOT,
    text=True,
  ).strip()
  common_dir = Path(raw)
  if not common_dir.is_absolute():
    common_dir = REPO_ROOT / common_dir
  return common_dir / name


LOCAL_PRIVATE_PATTERNS = repository_common_git_path("tess-private-patterns")
TOKEN_LIMIT = 24_000
ZERO_SHA_RE = re.compile(r"^0+$")
PUSH_SHA_RE = re.compile(r"^[0-9a-f]{40,64}$")
CMAKE_TEST_TARGET_RE = re.compile(
  r"(?:add_executable\(\s*|add_test\(\s*NAME\s+)"
  r"(tess_[A-Za-z0-9_]+)"
)

ByteReader = Callable[[str], bytes]


class RepositoryReadError(ValueError):
  """Reports a Git path/blob that could not be inspected safely."""


def load_private_patterns(
  path: Path = LOCAL_PRIVATE_PATTERNS,
) -> tuple[re.Pattern[bytes], ...]:
  """Return generic deny patterns plus optional repository-local patterns."""
  patterns = list(PRIVATE_PATTERNS + LEAK_PATTERNS)
  try:
    lines = path.read_bytes().splitlines()
  except FileNotFoundError:
    return tuple(patterns)
  except OSError as error:
    raise ValueError(f"cannot read local private patterns: {error}") from error

  for line_number, raw_line in enumerate(lines, start=1):
    expression = raw_line.strip()
    if not expression or expression.startswith(b"#"):
      continue
    try:
      patterns.append(re.compile(expression, re.IGNORECASE))
    except re.error as error:
      raise ValueError(
        f"{path}:{line_number}: invalid byte regex: {error}"
      ) from error
  return tuple(patterns)


def ensure_identity_patterns(path: Path, user_name: str) -> int:
  """Append one escaped full-name rule to the local deny file."""
  normalized = " ".join(user_name.split())
  if len(normalized) < 2:
    return 0
  expressions = [
    rb"(?<![A-Za-z0-9_])"
    + re.escape(normalized.encode("utf-8"))
    + rb"(?![A-Za-z0-9_])"
  ]

  try:
    existing = path.read_bytes()
  except FileNotFoundError:
    existing = b"# Local identity deny patterns; never commit this file.\n"
  existing_lines = set(existing.splitlines())
  additions = [item for item in expressions if item not in existing_lines]
  if not additions:
    return 0

  path.parent.mkdir(parents=True, exist_ok=True)
  separator = b"" if existing.endswith(b"\n") else b"\n"
  path.write_bytes(existing + separator + b"\n".join(additions) + b"\n")
  return len(additions)


def main() -> int:
  parser = argparse.ArgumentParser()
  parser.add_argument(
    "command",
    choices=HOOK_NAMES + ("install", "list", "ci", "_token-check"),
  )
  parser.add_argument("args", nargs=argparse.REMAINDER)
  parsed = parser.parse_args()

  os.chdir(REPO_ROOT)
  if parsed.command == "install":
    return install_hooks()
  if parsed.command == "list":
    return list_hooks()
  if parsed.command == "ci":
    return ci_checks()
  if parsed.command == "_token-check":
    return token_check_impl(tracked="--tracked" in parsed.args)
  if parsed.command == "pre-commit":
    return pre_commit()
  if parsed.command == "commit-msg":
    return commit_msg(parsed.args)
  if parsed.command == "pre-push":
    return pre_push(parsed.args)
  return 2


def run(
  argv: list[str],
  *,
  check: bool = False,
  capture: bool = False,
  stdin: str | None = None,
  env: dict[str, str] | None = None,
) -> subprocess.CompletedProcess[str]:
  result = subprocess.run(
    argv,
    check=False,
    input=stdin,
    text=True,
    env=env,
    stdout=subprocess.PIPE if capture else None,
    stderr=subprocess.STDOUT if capture else None,
  )
  if check and result.returncode != 0:
    if capture and result.stdout:
      print(result.stdout, end="")
    raise subprocess.CalledProcessError(result.returncode, argv)
  return result


def uv_dev_command(uv: str, *args: str) -> list[str]:
  """Build an isolated command using the compiled development lock."""
  return [
    uv,
    "run",
    "--no-project",
    "--with-requirements",
    str(DEV_REQUIREMENTS),
    "--",
    *args,
  ]


def status(message: str) -> None:
  print(f"[tess hooks] {message}", flush=True)


def fail(message: str) -> int:
  print(f"[tess hooks] error: {message}", file=sys.stderr, flush=True)
  return 1


def git_bytes(argv: list[str], repo_root: Path = REPO_ROOT) -> bytes:
  """Run one read-only Git command and return its exact byte output."""
  result = subprocess.run(
    ["git", *argv],
    cwd=repo_root,
    check=False,
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
  )
  if result.returncode != 0:
    detail = result.stderr.decode("utf-8", errors="replace").strip()
    suffix = f": {detail}" if detail else ""
    raise RepositoryReadError(
      f"git {' '.join(argv)} failed with {result.returncode}{suffix}"
    )
  return result.stdout


def nul_paths(data: bytes) -> list[str]:
  """Decode Git's NUL-delimited path output without losing odd names."""
  return [os.fsdecode(item) for item in data.split(b"\0") if item]


def staged_files(repo_root: Path = REPO_ROOT) -> list[str]:
  return nul_paths(
    git_bytes(
      [
        "diff",
        "--cached",
        "--name-only",
        "--diff-filter=ACMRT",
        "-z",
      ],
      repo_root,
    )
  )


def tracked_files(repo_root: Path = REPO_ROOT) -> list[str]:
  return nul_paths(git_bytes(["ls-files", "-z"], repo_root))


def index_entries(
  repo_root: Path = REPO_ROOT,
) -> dict[str, tuple[bytes, bytes]]:
  """Return stage-zero index modes and object IDs keyed by exact path."""
  entries: dict[str, tuple[bytes, bytes]] = {}
  for record in git_bytes(["ls-files", "--stage", "-z"], repo_root).split(
    b"\0"
  ):
    if not record:
      continue
    try:
      metadata, raw_path = record.split(b"\t", 1)
      mode, object_id, stage = metadata.split()
    except ValueError as error:
      raise RepositoryReadError("malformed git ls-files record") from error
    path = os.fsdecode(raw_path)
    if stage != b"0":
      raise RepositoryReadError(
        f"unmerged index entry cannot be scanned safely: {path!r}"
      )
    entries[path] = (mode, object_id)
  return entries


def read_index_blobs(
  paths: Iterable[str], repo_root: Path = REPO_ROOT
) -> dict[str, bytes]:
  """Read exact indexed blobs in one batch without following symlinks."""
  requested = list(dict.fromkeys(paths))
  if not requested:
    return {}
  entries = index_entries(repo_root)
  object_ids: list[bytes] = []
  for path in requested:
    entry = entries.get(path)
    if entry is None:
      raise RepositoryReadError(f"indexed path is unreadable: {path!r}")
    mode, object_id = entry
    if mode == b"160000":
      raise RepositoryReadError(
        f"gitlink cannot be scanned as a file blob: {path!r}"
      )
    object_ids.append(object_id)

  unique_ids = list(dict.fromkeys(object_ids))
  result = subprocess.run(
    ["git", "cat-file", "--batch"],
    cwd=repo_root,
    check=False,
    input=b"".join(object_id + b"\n" for object_id in unique_ids),
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
  )
  if result.returncode != 0:
    detail = result.stderr.decode("utf-8", errors="replace").strip()
    raise RepositoryReadError(f"git cat-file --batch failed: {detail}")
  output = result.stdout

  by_object: dict[bytes, bytes] = {}
  stream = io.BytesIO(output)
  for expected_id in unique_ids:
    header = stream.readline().rstrip(b"\n")
    parts = header.split()
    if len(parts) != 3 or parts[1] != b"blob":
      raise RepositoryReadError(
        f"indexed object is not a readable blob: {expected_id.decode()}"
      )
    object_id, _object_type, raw_size = parts
    if object_id != expected_id:
      raise RepositoryReadError(
        "git cat-file returned an unexpected indexed object"
      )
    try:
      size = int(raw_size)
    except ValueError as error:
      raise RepositoryReadError("invalid git cat-file size") from error
    data = stream.read(size)
    terminator = stream.read(1)
    if len(data) != size or terminator != b"\n":
      raise RepositoryReadError("truncated git cat-file batch output")
    by_object[object_id] = data
  if stream.read(1):
    raise RepositoryReadError("unexpected trailing git cat-file output")

  return {path: by_object[entries[path][1]] for path in requested}


def display_path(path: str) -> str:
  """Quote a path so control bytes cannot alter hook diagnostics."""
  return repr(path)


def print_paths(paths: Iterable[str]) -> None:
  """Print unique paths deterministically with control bytes escaped."""
  for path in sorted(set(paths), key=os.fsencode):
    print(display_path(path), file=sys.stderr)


def is_text_data(data: bytes) -> bool:
  """Apply Git's conventional NUL-byte heuristic to arbitrary files."""
  return b"\0" not in data[:8192]


def is_cpp_path(path: str) -> bool:
  return Path(path).suffix.lower() in CPP_EXTENSIONS


def has_cpp_changes(paths: list[str]) -> bool:
  return any(is_cpp_path(path) for path in paths)


def venv_tool(name: str) -> str | None:
  subdir = "Scripts" if os.name == "nt" else "bin"
  exe = name + (".exe" if os.name == "nt" else "")
  candidate = REPO_ROOT / ".venv" / subdir / exe
  if candidate.is_file() and os.access(candidate, os.X_OK):
    return str(candidate)
  return None


def clang_format_binary() -> str | None:
  return venv_tool("clang-format") or shutil.which("clang-format")


def git_clang_format_binary() -> str | None:
  return venv_tool("git-clang-format") or shutil.which("git-clang-format")


def check_node_containers(*args: str) -> int:
  scanner = SCRIPT_PATH.with_name("check_node_containers.py")
  return run([sys.executable, str(scanner), *args]).returncode


def pre_commit() -> int:
  status("running pre-commit checks")
  checks = (
    check_staged_whitespace,
    check_conflict_markers,
    check_public_safety,
    lambda: check_node_containers("--staged"),
    check_cpp_format,
    check_inventory_counts,
    check_token_limits,
    check_user_email,
  )
  for check in checks:
    rc = check()
    if rc != 0:
      return rc
  status("pre-commit checks passed")
  return 0


def ci_checks() -> int:
  status("running ci checks over tracked files")
  checks = (
    check_tracked_conflict_markers,
    check_tracked_public_safety,
    check_node_containers,
    check_repo_format,
    check_tracked_token_limits,
    check_agents_drift,
  )
  for check in checks:
    rc = check()
    if rc != 0:
      return rc
  status("ci checks passed")
  return 0


def check_staged_whitespace() -> int:
  result = run(["git", "diff", "--cached", "--check"], capture=True)
  if result.returncode != 0:
    print(result.stdout, end="")
    return fail("staged diff has whitespace errors")
  return 0


def find_conflict_markers(
  paths: Iterable[str],
  read_bytes: ByteReader,
) -> list[str]:
  offenders: list[str] = []
  for path in paths:
    data = read_bytes(path)
    if not is_text_data(data):
      continue
    for line in data.splitlines():
      if line.startswith((b"<<<<<<< ", b">>>>>>> ", b"||||||| ")) or (
        line == b"======="
      ):
        offenders.append(path)
        break
  return offenders


def check_conflict_markers() -> int:
  try:
    paths = staged_files()
    blobs = read_index_blobs(paths)
    offenders = find_conflict_markers(paths, blobs.__getitem__)
  except RepositoryReadError as error:
    return fail(str(error))
  if offenders:
    print_paths(offenders)
    return fail("staged files contain conflict markers")
  return 0


def check_tracked_conflict_markers() -> int:
  try:
    paths = tracked_files()
    blobs = read_index_blobs(paths)
    offenders = find_conflict_markers(paths, blobs.__getitem__)
  except RepositoryReadError as error:
    return fail(str(error))
  if offenders:
    print_paths(offenders)
    return fail("tracked files contain conflict markers")
  return 0


def find_private_matches(
  paths: Iterable[str],
  read_bytes: ByteReader,
  patterns: Iterable[re.Pattern[bytes]] | None = None,
) -> list[str]:
  if patterns is None:
    patterns = load_private_patterns()
  patterns = tuple(patterns)
  offenders: list[str] = []
  for path in paths:
    raw_path = os.fsencode(path)
    if any(pattern.search(raw_path) for pattern in patterns):
      offenders.append(path)
      continue
    data = read_bytes(path)
    if not is_text_data(data):
      continue
    for pattern in patterns:
      if pattern.search(data):
        offenders.append(path)
        break
  return offenders


def check_public_safety() -> int:
  try:
    paths = staged_files()
    blobs = read_index_blobs(paths)
    offenders = find_private_matches(paths, blobs.__getitem__)
  except ValueError as error:
    return fail(str(error))
  if offenders:
    print_paths(offenders)
    return fail("staged files match public-safety deny patterns")
  return 0


def check_tracked_public_safety() -> int:
  try:
    paths = tracked_files()
    blobs = read_index_blobs(paths)
    offenders = find_private_matches(paths, blobs.__getitem__)
  except ValueError as error:
    return fail(str(error))
  if offenders:
    print_paths(offenders)
    return fail("tracked files match public-safety deny patterns")
  return 0


# Files whose edits can move a declared inventory count. The repository
# already carries tests that check those counts; the cost of forgetting
# to run them is a red pull request, which has happened twice.
INVENTORY_TRIGGERS = (
  "examples/CMakeLists.txt",
  ".github/workflows/ci.yml",
  "tests/CMakeLists.txt",
)
INVENTORY_TESTS = (
  "tests/test_git_hooks.py",
  "tests/test_git_hooks_pages_smoke.py",
  "tests/test_git_hooks_test_selection.py",
  "tests/test_git_hooks_workflows.py",
  "tests/test_ci_reliability.py",
)


def check_inventory_counts() -> int:
  """Runs the inventory tests when a change can move a declared count.

  These assert exact example and smoke counts against the CMake
  declarations. They are cheap (a few seconds) and only run when a
  triggering file is staged, so ordinary commits pay nothing.
  """
  try:
    paths = staged_files()
  except RepositoryReadError as error:
    return fail(str(error))
  if not any(path in INVENTORY_TRIGGERS for path in paths):
    return 0
  command = inventory_pytest_command()
  if command is None:
    return fail(
      "inventory tests need pytest: create .venv from requirements-dev.txt, "
      "install uv, or install pytest for the hook interpreter"
    )
  completed = run(
    command, capture=True, env=environment_without_repository_bindings()
  )
  if completed.returncode != 0:
    tail = "\n".join((completed.stdout or "").strip().splitlines()[-12:])
    return fail("inventory tests failed:\n" + tail)
  return 0


def environment_without_repository_bindings() -> dict[str, str]:
  """Returns the environment without the variables Git exports to hooks.

  Git hands a hook GIT_DIR, GIT_INDEX_FILE and related variables. A child
  that runs git in a scratch repository would inherit them and act on the
  committing checkout instead, so tests launched from a hook run without
  them.
  """
  listed = subprocess.run(
    ["git", "rev-parse", "--local-env-vars"],
    check=False, capture_output=True, text=True,
  )
  names = set(listed.stdout.split()) if listed.returncode == 0 else set()
  names.update(("GIT_DIR", "GIT_INDEX_FILE", "GIT_WORK_TREE", "GIT_PREFIX"))
  return {
    name: value for name, value in os.environ.items() if name not in names
  }


def module_available(name: str) -> bool:
  import importlib.util

  return importlib.util.find_spec(name) is not None


def inventory_pytest_command() -> list[str] | None:
  """Prefers pinned pytest: .venv, then the locked uv environment."""
  args = ["-m", "pytest", "-q", *INVENTORY_TESTS]
  # Every venv provides `python`; Windows venvs have no `python3.exe`.
  python = venv_tool("python")
  if python is not None:
    return [python, *args]
  uv = shutil.which("uv")
  if uv is not None:
    return uv_dev_command(uv, "python", *args)
  if module_available("pytest"):
    return [sys.executable, *args]
  return None


def check_cpp_format() -> int:
  try:
    paths = staged_files()
  except RepositoryReadError as error:
    return fail(str(error))
  if not has_cpp_changes(paths):
    return 0
  tool = git_clang_format_binary()
  if tool is None:
    return fail("git-clang-format is required for staged C++ formatting")

  command = [
    tool,
    "--cached",
    "--diff",
    "--extensions",
    "c,cc,cpp,h,hpp",
  ]
  pinned = venv_tool("clang-format")
  if pinned is not None:
    command[1:1] = ["--binary", pinned]
  result = run(command, capture=True)
  output = result.stdout.strip()
  if result.returncode != 0:
    if output:
      print(output)
    return fail("git-clang-format failed")
  clean_markers = (
    "clang-format did not modify any files",
    "no modified files to format",
  )
  if output and not any(marker in output.lower() for marker in clean_markers):
    print(result.stdout, end="")
    return fail("staged C++ changes need clang-format")
  return 0


def check_repo_format() -> int:
  try:
    paths = [path for path in tracked_files() if is_cpp_path(path)]
  except RepositoryReadError as error:
    return fail(str(error))
  if not paths:
    return 0
  tool = clang_format_binary()
  if tool is None:
    return fail("clang-format is required for tracked C++ formatting")
  result = run([tool, "--dry-run", "-Werror", *paths], capture=True)
  if result.returncode != 0:
    if result.stdout:
      print(result.stdout, end="", flush=True)
    return fail("tracked C++ files need clang-format")
  return 0


def check_token_limits() -> int:
  try:
    paths = staged_files()
  except RepositoryReadError as error:
    return fail(str(error))
  if not paths:
    return 0
  uv = shutil.which("uv")
  if uv is None:
    return fail("uv is required for staged-file tiktoken checks")
  result = run(
    uv_dev_command(
      uv,
      "python",
      str(SCRIPT_PATH),
      "_token-check",
    ),
    capture=True,
  )
  if result.returncode != 0:
    if result.stdout:
      print(result.stdout, end="")
    return fail("staged-file token limit check failed")
  if result.stdout:
    print(result.stdout, end="")
  return 0


def check_tracked_token_limits() -> int:
  try:
    import tiktoken  # type: ignore[import-not-found]  # noqa: F401
  except ImportError:
    uv = shutil.which("uv")
    if uv is None:
      return fail("tiktoken or uv is required for tracked-file token checks")
    result = run(
      uv_dev_command(
        uv,
        "python",
        str(SCRIPT_PATH),
        "_token-check",
        "--tracked",
      ),
      capture=True,
    )
    if result.stdout:
      print(result.stdout, end="")
    if result.returncode != 0:
      return fail("tracked-file token limit check failed")
    return 0
  rc = token_check_impl(tracked=True)
  if rc != 0:
    return fail("tracked-file token limit check failed")
  return 0


def find_token_overruns(
  paths: Iterable[str],
  read_bytes: ByteReader,
  encoder,
) -> list[tuple[str, int]]:
  too_large: list[tuple[str, int]] = []
  for path in paths:
    data = read_bytes(path)
    if not is_text_data(data):
      continue
    text = data.decode("utf-8", errors="replace")
    count = len(encoder.encode(text))
    if count >= TOKEN_LIMIT:
      too_large.append((path, count))
  return too_large


def token_encoder():
  """Return the tokenizer used by the GPT-5 file-size policy."""
  import tiktoken  # type: ignore[import-not-found]

  return tiktoken.encoding_for_model("gpt-5")


def token_check_impl(tracked: bool = False) -> int:
  try:
    paths = tracked_files() if tracked else staged_files()
    blobs = read_index_blobs(paths)
  except RepositoryReadError as error:
    return fail(str(error))
  label = "tracked" if tracked else "staged"
  too_large = find_token_overruns(
    paths,
    blobs.__getitem__,
    token_encoder(),
  )
  if too_large:
    for path, count in too_large:
      print(f"{display_path(path)}: {count}", flush=True)
    return 1
  print(f"all {label} files < {TOKEN_LIMIT} GPT-5 tokens")
  return 0


def extract_cmake_test_targets(text: str) -> list[str]:
  return CMAKE_TEST_TARGET_RE.findall(text)


def agents_fragment_issues(
  cmake_text: str,
  pytest_names: Iterable[str],
  fragments: dict[str, str],
) -> list[str]:
  """Issues keeping tests/agents.d/ an exact mirror of the test set.

  Every add_executable(tess_*) target, add_test(NAME tess_*) test, and every
  tests/test_*.py file must have a fragment named `<name>.md` whose first
  line is `# <name>` and whose body is nonempty; a fragment matching neither
  is an orphan, so a renamed or removed test cannot leave stale documentation
  behind.
  """
  expected = set(extract_cmake_test_targets(cmake_text))
  expected.update(pytest_names)
  issues: list[str] = []
  seen: set[str] = set()
  for filename in sorted(fragments):
    name = filename.removesuffix(".md")
    seen.add(name)
    if name not in expected:
      issues.append(
        f"tests/agents.d/{filename}: no matching test target or"
        " tests/test_*.py file"
      )
      continue
    lines = fragments[filename].splitlines()
    if not lines or lines[0] != f"# {name}":
      issues.append(
        f"tests/agents.d/{filename}: first line must be '# {name}'"
      )
      continue
    if not any(line.strip() for line in lines[1:]):
      issues.append(f"tests/agents.d/{filename}: fragment body is empty")
  for name in sorted(expected - seen):
    issues.append(
      f"tests/agents.d/{name}.md: missing fragment for {name}"
    )
  return issues


def check_agents_drift() -> int:
  # Non-recursive on purpose: only top-level tests/test_*.py files and
  # tests/agents.d/*.md fragments participate in the mirror; other files
  # and subdirectories are outside the contract.
  tests_dir = REPO_ROOT / "tests"
  fragments_dir = tests_dir / "agents.d"
  # errors="replace", not "ignore": a malformed byte inside a heading must
  # surface as a heading mismatch, not be silently dropped into a pass.
  fragments = {
    path.name: path.read_text(encoding="utf-8", errors="replace")
    for path in sorted(fragments_dir.glob("*.md"))
  }
  issues = agents_fragment_issues(
    (REPO_ROOT / "CMakeLists.txt").read_text(
      encoding="utf-8", errors="ignore"
    )
    + (tests_dir / "CMakeLists.txt").read_text(
      encoding="utf-8", errors="ignore"
    ),
    sorted(path.name for path in tests_dir.glob("test_*.py")),
    fragments,
  )
  if issues:
    print("\n".join(issues), file=sys.stderr)
    return fail("tests/agents.d is out of sync with the test set above")
  return 0


def is_github_noreply_email(email: str) -> bool:
  """Accept GitHub's current numeric and legacy noreply forms."""
  return bool(
    re.fullmatch(
      r"(?:\d+\+)?[A-Za-z0-9-]+@users\.noreply\.github\.com",
      email,
    )
  )


def check_user_email() -> int:
  result = run(["git", "config", "--get", "user.email"], capture=True)
  email = result.stdout.strip() if result.returncode == 0 else ""
  if not is_github_noreply_email(email):
    return fail(
      "set git user.email to your GitHub noreply address for this repo"
    )
  return 0


def commit_msg(args: list[str]) -> int:
  if not args:
    return fail("commit-msg hook expected the commit message path")
  message_path = Path(args[0])
  text = message_path.read_text(encoding="utf-8", errors="ignore")
  lines = [line.rstrip() for line in text.splitlines()]
  subject = next(
    (line for line in lines if line and not line.startswith("#")),
    "",
  )
  if not subject:
    return fail("commit message subject is empty")
  if len(subject) > 72:
    return fail("commit message subject must be 72 characters or less")
  return 0


@dataclass(frozen=True)
class PushRef:
  local_ref: str
  local_sha: str
  remote_ref: str
  remote_sha: str

  def is_delete(self) -> bool:
    return bool(ZERO_SHA_RE.fullmatch(self.local_sha))

  def is_new(self) -> bool:
    return bool(ZERO_SHA_RE.fullmatch(self.remote_sha))


def parse_push_refs(text: str) -> list[PushRef]:
  refs: list[PushRef] = []
  for line in text.splitlines():
    parts = line.split()
    if len(parts) != 4:
      continue
    local_ref, local_sha, remote_ref, remote_sha = parts
    if not (
      PUSH_SHA_RE.fullmatch(local_sha) and PUSH_SHA_RE.fullmatch(remote_sha)
    ):
      continue
    refs.append(PushRef(local_ref, local_sha, remote_ref, remote_sha))
  return refs


def read_push_refs() -> list[PushRef]:
  if sys.stdin is None or sys.stdin.isatty():
    return []
  return parse_push_refs(sys.stdin.read())


# Pre-push test selection (redesign sections 3.7 and 6): changed paths
# map to CTest labels declared in tests/CMakeLists.txt. The mapping
# fails open — anything unrecognized selects the full suite, and only
# provably inert paths (docs) or compile-only paths (examples, bench)
# downgrade to a build without tests.
SUBSYSTEM_LABELS = frozenset((
  "block", "core", "debug", "diagnostics", "ecs", "experimental",
  "gpu", "maintenance", "navigation", "ops", "path", "persistence", "query",
  "sim", "spatial", "storage", "topology",
))

# core/ and the umbrella/aggregate headers reach everything; treat
# them as full-suite triggers rather than trusting a single label.
FULL_SUITE_SUBSYSTEMS = frozenset(("core", "storage"))

# .github/ is NOT inert: workflow changes decide whether the
# authoritative CI gates run, so they fail open to the full suite.
INERT_PREFIXES = ("docs/",)
INERT_SUFFIXES = (".md",)
INERT_FILES = frozenset((
  "LICENSE", ".gitignore", ".gitattributes", "CODEOWNERS",
))

DISCOVER_CALL_RE = re.compile(
  r"tess_discover_tests\(\s*(\w+)", re.MULTILINE
)


def gtest_targets(
  cmake_lists: Path = REPO_ROOT / "tests" / "CMakeLists.txt",
) -> frozenset[str]:
  """Targets registered through tess_discover_tests."""
  try:
    text = cmake_lists.read_text(encoding="utf-8")
  except OSError:
    return frozenset()
  return frozenset(DISCOVER_CALL_RE.findall(text))


def classify_push_paths(
  names: Iterable[str],
  targets: frozenset[str],
) -> tuple[str, frozenset[str]]:
  """Map changed paths to ("full" | "select" | "build-only", labels).

  Zero selected labels NEVER silently means build-only: only paths
  positively classified as inert or compile-only downgrade, and any
  unrecognized path selects the full suite.
  """
  labels: set[str] = set()
  build_only = False
  for name in names:
    base = name.rsplit("/", 1)[-1]
    if (
      name.startswith(INERT_PREFIXES)
      or name.endswith(INERT_SUFFIXES)
      or base in INERT_FILES
    ):
      continue
    if name == "bench/tess_diagnostics_alloc_hooks.cc":
      # Compiled into dev test targets, not only benchmarks.
      return ("full", frozenset())
    if name.startswith(("examples/", "bench/")):
      build_only = True
      continue
    if name.startswith("include/tess/"):
      remainder = name[len("include/tess/"):]
      subsystem, _, rest = remainder.partition("/")
      if (
        rest
        and subsystem in SUBSYSTEM_LABELS
        and subsystem not in FULL_SUITE_SUBSYSTEMS
      ):
        labels.add(f"subsystem:{subsystem}")
        continue
      # Umbrella headers, version.h.in, core/, storage/, or an
      # unknown subsystem: everything may depend on it.
      return ("full", frozenset())
    if name.startswith("tests/"):
      stem = base[:-3] if base.endswith(".cc") else ""
      if stem in targets and stem not in CONDITIONAL_TARGETS:
        labels.add(f"target:{stem}")
        continue
      # Helpers, fixtures, goldens, CMakeLists, unknown sources.
      return ("full", frozenset())
    # tools/, cmake/, CMakeLists.txt, presets, anything else.
    return ("full", frozenset())
  if labels:
    return ("select", frozenset(labels))
  if build_only:
    return ("build-only", frozenset())
  # Nothing but inert paths changed.
  return ("build-only", frozenset())


def selection_regex(labels: frozenset[str]) -> str:
  """One delimiter-anchored ORed -L expression.

  Repeated -L flags AND in ctest, so the selection is a single ORed
  regex. Labels may arrive from CMake either as separate entries or
  as one ;-joined string (the gtest_discover_tests PROPERTIES
  forwarding differs across CMake versions), so alternatives anchor
  on start/end-or-semicolon rather than ^$ alone.
  """
  alternatives = sorted(labels | {"prepush:always"})
  joined = "|".join(re.escape(label) for label in alternatives)
  return f"(^|;)({joined})(;|$)"


# Targets behind configure options are absent from the dev build; a
# target label naming one selects zero tests, so their sources fail
# open to the full suite instead.
CONDITIONAL_TARGETS = frozenset({"tess_grid_benchmark_data_test"})


def push_destination_remote(
  hook_args: Sequence[str],
  repo_root: Path = REPO_ROOT,
) -> str | None:
  """Return a verified named push remote, or None on ambiguity."""
  if len(hook_args) != 2 or any(not value for value in hook_args):
    return None
  remote, location = hook_args
  try:
    push_urls = {
      os.fsdecode(value)
      for value in git_bytes(
        ["remote", "get-url", "--push", "--all", "--", remote],
        repo_root,
      ).splitlines()
      if value
    }
  except RepositoryReadError:
    return None
  return remote if location in push_urls else None


def new_branch_merge_base(
  ref: PushRef,
  remote: str,
  repo_root: Path = REPO_ROOT,
) -> str | None:
  """Resolve one safe local default-branch base for a new branch."""
  if not ref.remote_ref.startswith("refs/heads/"):
    return None
  remote_prefix = f"refs/remotes/{remote}/"
  try:
    git_bytes(["check-ref-format", ref.remote_ref], repo_root)
    targets = git_bytes(
      ["symbolic-ref", "--quiet", f"{remote_prefix}HEAD"], repo_root
    ).splitlines()
    if len(targets) != 1:
      return None
    target = os.fsdecode(targets[0])
    if (
      not target.startswith(remote_prefix)
      or target == f"{remote_prefix}HEAD"
    ):
      return None
    bases = git_bytes(
      ["merge-base", "--all", target, ref.local_sha], repo_root
    ).splitlines()
  except RepositoryReadError:
    return None
  if len(bases) != 1:
    return None
  base = os.fsdecode(bases[0])
  if ZERO_SHA_RE.fullmatch(base) or not PUSH_SHA_RE.fullmatch(base):
    return None
  return base


def push_range_paths(
  updates: list[PushRef],
  hook_args: Sequence[str] = (),
  repo_root: Path = REPO_ROOT,
) -> list[str] | None:
  """Union of changed paths across refs; None means fail open."""
  if not updates:
    # Manual invocation or fully malformed ref input: never downgrade
    # to build-only on absent evidence.
    return None
  names: list[str] = []
  remote: str | None = None
  if any(ref.is_new() for ref in updates):
    remote = push_destination_remote(hook_args, repo_root)
    if remote is None:
      return None
  for ref in updates:
    if ref.is_new():
      if remote is None:
        return None
      base = new_branch_merge_base(ref, remote, repo_root)
      if base is None:
        return None
    else:
      base = ref.remote_sha
    try:
      names.extend(
        nul_paths(
          git_bytes(
            [
              "diff", "--name-only", "--no-renames", "-z",
              f"{base}..{ref.local_sha}",
            ],
            repo_root,
          )
        )
      )
    except RepositoryReadError:
      return None
  return names


def pre_push(hook_args: Sequence[str] = ()) -> int:
  refs = read_push_refs()
  status("running pre-push checks")
  updates = [ref for ref in refs if not ref.is_delete()]
  if refs and not updates:
    status("push only deletes remote refs; skipping build and tests")
    return 0
  head = run(["git", "rev-parse", "HEAD"], capture=True)
  head_sha = head.stdout.strip() if head.returncode == 0 else ""
  for ref in updates:
    if ref.local_sha != head_sha:
      status(
        "WARNING: pushed "
        f"{ref.local_ref} ({ref.local_sha[:12]}) is not the "
        "worktree HEAD; the checks below validate the worktree, "
        "not that commit (see docs/git-hooks.md)"
      )
  commands = [
    ["cmake", "--preset", "dev"],
    ["cmake", "--build", "--preset", "dev"],
  ]
  if os.environ.get("TESS_PREPUSH_FULL", "") == "1":
    # Opt-in full cycle: unfiltered suite plus the consumer smokes.
    # Never includes benchmarks or the python tool tests — CI's PR
    # tier owns both (bench-smoke job; hook-backstop pytest).
    status("TESS_PREPUSH_FULL=1: full suite and consumer smokes")
    commands.extend([
      ["ctest", "--preset", "dev"],
      ["tools/install_smoke.sh"],
      ["tools/fetchcontent_smoke.sh"],
    ])
  else:
    names = push_range_paths(updates, hook_args)
    if names is None:
      verdict, labels = ("full", frozenset())
      status("push range unresolvable; running the full suite")
    else:
      verdict, labels = classify_push_paths(names, gtest_targets())
    if verdict == "select":
      regex = selection_regex(labels)
      status(
        "running the affected-test subset "
        f"({', '.join(sorted(labels))}; TESS_PREPUSH_FULL=1 for the "
        "full cycle)"
      )
      commands.append(["ctest", "--preset", "dev", "-L", regex])
    elif verdict == "build-only":
      status(
        "no test-affecting changes; configure+build only "
        "(TESS_PREPUSH_FULL=1 for the full cycle)"
      )
    else:
      status("running the full test suite")
      commands.append(["ctest", "--preset", "dev"])
  for command in commands:
    result = run(command)
    if result.returncode != 0:
      return fail(f"command failed: {' '.join(command)}")
  status("pre-push checks passed")
  return 0


def diff_paths(
  *revisions: str,
  repo_root: Path = REPO_ROOT,
) -> list[str]:
  """Return exact NUL-delimited pathnames changed by a Git diff."""
  return nul_paths(
    git_bytes(
      ["diff", "--name-only", "-z", *revisions],
      repo_root,
    )
  )


MINIMUM_PYTHON = (3, 11)


def install_hooks() -> int:
  if tuple(sys.version_info[:2]) < MINIMUM_PYTHON:
    return fail(
      "install hooks with Python "
      + ".".join(map(str, MINIMUM_PYTHON))
      + " or newer"
    )
  identity = run(["git", "config", "--get", "user.name"], capture=True)
  if identity.returncode == 0 and identity.stdout.strip():
    try:
      added = ensure_identity_patterns(
        LOCAL_PRIVATE_PATTERNS, identity.stdout.strip()
      )
    except OSError as error:
      return fail(f"cannot update local identity patterns: {error}")
    if added:
      status(f"installed {added} local identity deny patterns")
  if supports_config_hooks():
    install_config_hooks()
  else:
    install_hooks_path()
  return list_hooks()


def supports_config_hooks() -> bool:
  # An empty hook list exits 1 even on Git that supports config hooks, so
  # probe with a transient configured hook rather than the current config.
  result = run(
    [
      "git",
      "-c",
      "hook.tess-probe.event=pre-commit",
      "-c",
      "hook.tess-probe.command=true",
      "hook",
      "list",
      "pre-commit",
    ],
    capture=True,
  )
  return result.returncode == 0


def install_config_hooks() -> None:
  status("installing Git config hooks")
  interpreter = hook_interpreter()
  keys = [
    f"hook.tess-{name}.{field}"
    for name in HOOK_NAMES
    for field in ("command", "event")
  ]
  previous = {key: config_values(key) for key in keys}
  try:
    for name in HOOK_NAMES:
      key = f"hook.tess-{name}"
      # Git invokes these hooks at the active checkout root. Do not bind
      # shared repository configuration to a linked checkout that may later
      # be removed.
      script = SCRIPT_PATH.relative_to(REPO_ROOT).as_posix()
      command = command_line([str(interpreter), script, name])
      run(
        ["git", "config", "--local", "--replace-all", f"{key}.command",
         command],
        check=True,
      )
      run(
        ["git", "config", "--local", "--replace-all", f"{key}.event", name],
        check=True,
      )
  except BaseException:
    # Configured hooks run in addition to core.hooksPath, so a partial
    # registration would run some checks twice. Restore the prior values.
    restore_config_values(previous)
    raise
  # Keep the compatibility hook active until every configured hook is installed.
  clear_compat_hooks_path()


def checkout_roots() -> tuple[Path, ...]:
  """Returns every worktree path, as listed and resolved.

  Hook configuration is shared by all worktrees of the repository, so an
  interpreter inside any of them may disappear with that worktree.
  """
  roots = {REPO_ROOT, REPO_ROOT.resolve()}
  listed = run(["git", "worktree", "list", "--porcelain"], capture=True)
  if listed.returncode == 0:
    for line in listed.stdout.splitlines():
      if line.startswith("worktree "):
        path = Path(line.removeprefix("worktree "))
        roots.update((path, path.resolve()))
  return tuple(roots)


def hook_interpreter() -> Path:
  """Returns the interpreter path to record in shared hook configuration.

  Keep the path as invoked: package managers expose stable launchers that
  symlink into versioned directories, and resolving them would pin a path
  that a patch upgrade removes. Follow links one hop at a time only while
  the path lies inside a worktree, so a checkout venv records the stable
  base it was created from; a copied venv interpreter falls back to the
  interpreter in its pyvenv.cfg home, then to the base executable. Reject
  any interpreter that remains in or resolves into a worktree.
  """
  roots = checkout_roots()

  def located(path: Path) -> Path:
    # Resolve directories, not the final link, so symlinked parents and
    # relative ".." targets are judged and followed as the filesystem does.
    return path.parent.resolve() / path.name

  def inside(path: Path) -> bool:
    return any(located(path).is_relative_to(root) for root in roots)

  interpreter = Path(sys.executable).absolute()
  seen: set[Path] = set()
  while inside(interpreter) and located(interpreter).is_symlink():
    current = located(interpreter)
    if current in seen:
      break
    seen.add(current)
    # current.parent is real, so collapsing ".." here matches the filesystem
    # while leaving the target's own links as invoked.
    interpreter = Path(os.path.normpath(current.parent / os.readlink(current)))
  if inside(interpreter):
    base = venv_base_interpreter(interpreter)
    if base is not None:
      interpreter = base
  if inside(interpreter) or inside(interpreter.resolve()):
    raise ValueError("install hooks using persistent Python outside the checkout")
  return interpreter


def venv_base_interpreter(interpreter: Path) -> Path | None:
  """Returns the base interpreter of a venv whose interpreter is a copy.

  Prefer the venv's `home`, which records the launcher directory as
  invoked, over the base executable, which may already be resolved into a
  versioned directory.
  """
  home = None
  try:
    config = (Path(sys.prefix) / "pyvenv.cfg").read_text()
  except OSError:
    config = ""
  for line in config.splitlines():
    key, _, value = line.partition("=")
    if key.strip() == "home" and value.strip():
      home = Path(value.strip())
  if home is not None:
    minor = f"python{sys.version_info[0]}.{sys.version_info[1]}"
    for name in (minor, interpreter.name, "python3", "python"):
      candidate = home / name
      if candidate.is_file():
        return candidate
  base = getattr(sys, "_base_executable", "")
  return Path(base).absolute() if base else None


def config_values(key: str) -> list[str]:
  result = run(["git", "config", "--local", "--get-all", key], capture=True)
  return result.stdout.splitlines() if result.returncode == 0 else []


def restore_config_values(previous: dict[str, list[str]]) -> None:
  for key, values in previous.items():
    run(["git", "config", "--local", "--unset-all", key])
    for value in values:
      run(["git", "config", "--local", "--add", key, value])


def install_hooks_path() -> None:
  status("installing core.hooksPath compatibility hooks")
  run(
    ["git", "config", "--local", "core.hooksPath", "tools/git-hooks"],
    check=True,
  )


def clear_compat_hooks_path() -> None:
  value = run(
    ["git", "config", "--local", "--get", "core.hooksPath"],
    capture=True,
  )
  if value.returncode == 0 and value.stdout.strip() == "tools/git-hooks":
    run(["git", "config", "--local", "--unset", "core.hooksPath"])


def command_line(parts: list[str]) -> str:
  if os.name == "nt":
    return subprocess.list2cmdline(parts)
  import shlex

  return shlex.join(parts)


def list_hooks() -> int:
  config = run(
    [
      "git",
      "config",
      "--local",
      "--get-regexp",
      r"^(hook\.|core\.hooksPath)",
    ],
    capture=True,
  )
  if config.returncode == 0 and config.stdout:
    print(config.stdout, end="")
  else:
    status("no local hook configuration found")
  if supports_config_hooks():
    for name in HOOK_NAMES:
      result = run(
        ["git", "hook", "list", "--show-scope", name],
        capture=True,
      )
      if result.returncode == 0 and result.stdout:
        print(result.stdout, end="")
  return 0


if __name__ == "__main__":
  raise SystemExit(main())
