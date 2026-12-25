#!/usr/bin/env python3
"""Reject ordered node containers in indexed C++ files.

Run at the repository root. This checks spellings, not name lookup or
macro expansion. It cannot resolve aliases or unqualified uses. Baselines
are optional JSON objects mapping repository-relative paths to counts.
"""

import argparse
from bisect import bisect_right
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys


SUFFIXES = (
  ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
  ".inc", ".inl", ".ipp", ".tpp", ".ixx", ".cppm", ".mm", ".cu", ".cuh",
)
# Consume comments and literals together so neither can open the other.
# A digit separator in a numeric literal is not a character quote.
LEXEMES = re.compile(
  r'(?P<comment>//(?:\\\r?\n|[^\n])*|/\*.*?(?:\*/|\Z))'
  r'|(?:u8|[uUL])?R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"'
  r'|"(?:\\.|[^"\\\n])*"'
  r"|\b[0-9][\w']*"
  r"|'(?:\\.|[^'\\\n])*'",
  re.DOTALL,
)
EXCEPTION = re.compile(r"\bnode-container-ok:[ \t]*\S")
USES = re.compile(
  r"\bstd\s*::\s*(?:pmr\s*::\s*)?(?:multi)?(?:map|set)\b"
  r"|^[ \t]*#[ \t]*include[ \t]*<(?:map|set)>",
  re.MULTILINE,
)


def scan(source: str) -> list[tuple[int, str]]:
  """Return one (physical line, spelling) per unexcused occurrence."""
  starts = [0] + [m.end() for m in re.finditer("\n", source)]
  excused = set()

  def mask(match: re.Match) -> str:
    text = match.group()
    if match["comment"]:
      first = bisect_right(starts, match.start())
      for offset, line in enumerate(text.removesuffix("*/").split("\n")):
        if EXCEPTION.search(line):
          excused.add(first + offset)
      return re.sub(r"[^\n]", " ", text)
    if text[0].isdigit():
      return text
    # A literal, unlike a comment, separates tokens with more than whitespace.
    return re.sub(r"[^\n]", "@", text)

  code = LEXEMES.sub(mask, source)
  hits = []
  for match in USES.finditer(code):
    line = bisect_right(starts, match.start())
    if line not in excused:
      hits.append((line, re.sub(r"\s+", "", match.group())))
  return hits


def indexed_sources(staged: bool):
  """Read blobs by object ID, never following worktree paths or symlinks."""
  if subprocess.check_output(["git", "rev-parse", "--show-prefix"]) != b"\n":
    raise ValueError("run from the repository root")
  changed = None
  if staged:
    changed = set(subprocess.check_output([
      "git", "diff", "--cached", "--name-only", "--diff-filter=ACMRT", "-z",
    ]).split(b"\0"))
  entries = subprocess.check_output(["git", "ls-files", "--stage", "-z"])
  files = {}
  for record in entries.split(b"\0"):
    if not record:
      continue
    metadata, raw_path = record.split(b"\t", 1)
    mode, oid, stage = metadata.split()
    path = os.fsdecode(raw_path)
    if stage != b"0":
      raise ValueError(f"unmerged path {path!r}")
    if changed is not None and raw_path not in changed:
      continue
    if path.lower().removesuffix(".in").endswith(SUFFIXES):
      if mode == b"160000":
        raise ValueError(f"cannot scan gitlink {path!r}")
      files[path] = oid

  if not files:
    return
  data = io.BytesIO(subprocess.check_output(
    ["git", "cat-file", "--batch"],
    input=b"".join(oid + b"\n" for oid in files.values()),
  ))
  for path, oid in files.items():
    header = data.readline().split()
    if len(header) != 3 or header[:2] != [oid, b"blob"]:
      raise ValueError(f"cannot read indexed blob {path!r}")
    source = data.read(int(header[2]))
    if data.read(1) != b"\n":
      raise ValueError(f"truncated indexed blob {path!r}")
    yield path, source.decode("utf-8-sig", errors="replace")


def reject_duplicates(pairs: list) -> dict:
  """A bad merge can leave two limits for a path. JSON would keep the last."""
  if len(dict(pairs)) != len(pairs):
    raise ValueError("baseline names a path twice")
  return dict(pairs)


def load_baseline(path: Path, staged: bool) -> dict[str, int]:
  if staged:
    relative = path.absolute().relative_to(Path.cwd()).as_posix()
    data = subprocess.check_output(["git", "cat-file", "blob", ":" + relative])
  else:
    data = path.read_bytes()
  counts = json.loads(data, object_pairs_hook=reject_duplicates)
  if not isinstance(counts, dict) or any(
    type(n) is not int or n < 0 for n in counts.values()
  ):
    raise ValueError("baseline must map paths to nonnegative integers")
  return counts


def format_counts(counts: dict[str, int]) -> str:
  remaining = {path: n for path, n in counts.items() if n}
  return json.dumps(remaining, sort_keys=True, indent=2) + "\n"


def create_baseline(path: Path) -> None:
  counts = {name: len(scan(text)) for name, text in indexed_sources(False)}
  with path.open("x", encoding="utf-8") as output:
    output.write(format_counts(counts))


def check(staged: bool, baseline: Path | None, update: bool) -> int:
  limits = load_baseline(baseline, staged) if baseline else {}
  counts = {}
  failed = False
  for path, source in indexed_sources(staged):
    hits = scan(source)
    counts[path] = len(hits)
    if len(hits) > limits.get(path, 0):
      failed = True
      if baseline:
        print(
          f"{ascii(path)[1:-1]}: {len(hits)} node containers, limit "
          f"{limits.get(path, 0)}. All are listed.", file=sys.stderr,
        )
      for line, name in hits:
        print(
          f"{ascii(path)[1:-1]}:{line}: {name} is banned. Use a sorted "
          "vector, an unordered container or a dense table.", file=sys.stderr,
        )

  for path, limit in sorted(limits.items()):
    if staged and path not in counts:
      continue
    count = counts.get(path, 0)
    if count < limit:
      print(f"{path!r}: node containers {limit} -> {count}")
  if update and baseline and not failed:
    baseline.write_text(format_counts(counts), encoding="utf-8")
  return int(failed)


def main() -> int:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("--staged", action="store_true", help="changed paths only")
  group = parser.add_mutually_exclusive_group()
  group.add_argument("--baseline", type=Path, help="existing JSON limits")
  group.add_argument("--create-baseline", type=Path, help="new JSON limits")
  parser.add_argument("--update", action="store_true", help="lower limits")
  args = parser.parse_args()
  if args.update and (args.staged or not args.baseline):
    parser.error("--update requires --baseline and a full scan")
  if args.create_baseline and args.staged:
    parser.error("--create-baseline requires a full scan")
  try:
    if args.create_baseline:
      create_baseline(args.create_baseline)
      return 0
    return check(args.staged, args.baseline, args.update)
  except (OSError, ValueError, subprocess.CalledProcessError) as error:
    print(f"node container check failed: {error}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
