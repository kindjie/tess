"""Tests for the network-address and token-family deny patterns.

Positives are built from concatenated fragments so this file never
contains the flagged byte sequences itself.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import git_hooks  # noqa: E402

# Positive/near-miss fixtures for each LEAK_PATTERNS entry, in order.
LEAK_CASES = (
  (b"host 19" + b"2.168.1.20 ready", b"version 19" + b"2.168.1"),
  (b"bind 1" + b"0.4.0.12:8080", b"release 1" + b"0.4.0.12.3"),
  (b"peer 17" + b"2.20.3.4", b"peer 17" + b"2.32.3.4"),
  (b"ssh builder" + b".lan", b"builder" + b".language"),
  (b"ssh box" + b".home.arpa", b"box" + b".arpa"),
  (b"box.tail1234" + b".ts.net", b"box" + b".ts.network"),
  (b"ssh://box" + b".local/repo", b"tile" + b".local()"),
  (b"AI" + b"za" + b"A" * 35, b"AI" + b"za" + b"A" * 34),
  (
    b"ey" + b"J" + b"a" * 10 + b".ey" + b"J" + b"b" * 10 + b"." + b"c" * 10,
    b"ey" + b"J" + b"a" * 10 + b".e" + b"yX" + b"b" * 10,
  ),
  (
    b"hooks.sl" + b"ack.com/services/T0A/B0B/abc123",
    b"hooks.sl" + b"ack.com/services/",
  ),
  (
    b"discord.com/api/web" + b"hooks/123/tok-en",
    b"discord.com/api/web" + b"hooks/",
  ),
  (b"np" + b"m_" + b"a" * 36, b"np" + b"m_" + b"a" * 35),
  (b"py" + b"pi-AgE" + b"a" * 20, b"py" + b"pi-AgE" + b"a" * 19),
  (b"Account" + b"Key=" + b"a" * 20, b"Account" + b"Key=" + b"a" * 19),
  (b"/var/fol" + b"ders/xy/T/build", b"/var/fol" + b"der/build"),
  (b"see fi" + b"le:///opt/x", b"rejects `fi" + b"le://` URLs"),
)


def test_leak_case_table_covers_every_pattern():
  assert len(LEAK_CASES) == len(git_hooks.LEAK_PATTERNS)


@pytest.mark.parametrize(
  ("index", "positive", "near_miss"),
  [(i, pos, neg) for i, (pos, neg) in enumerate(LEAK_CASES)],
)
def test_leak_pattern_fires_and_near_miss_passes(index, positive, near_miss):
  pattern = git_hooks.LEAK_PATTERNS[index]
  assert pattern.search(positive), f"pattern {index} missed its fixture"
  assert not pattern.search(near_miss), f"pattern {index} matched its near-miss"


# Realistic mentions beyond the one-pair table: (pattern index, text,
# whether it must match).
EDGE_CASES = (
  (0, b"reach 19" + b"2.168.1.20.", True),
  (0, b"build 19" + b"2.168.1.256", False),
  (1, b"SDK 1" + b"0.4.0.12 ships", False),
  (1, b"bad 1" + b"0.999.0.1:80", False),
  (1, b"net 1" + b"0.0.0.0/8", True),
  (1, b"ssh user@1" + b"0.0.0.5", True),
  (2, b"peer 17" + b"2.16.0.1:22", True),
  (3, b"ssh BUILDER" + b".LAN", True),
  (3, b"see builder" + b".lan.example.com", False),
  (6, b"http://host" + b".local.example.com/", False),
  (6, b"http://HOST" + b".LOCAL:8080/", True),
  (7, b"AI" + b"za" + b"A" * 36, False),
  (10, b"discord.com/api/v10/web" + b"hooks/123/tok", True),
  (15, b"the fi" + b"le:// scheme", False),
  (15, b"fi" + b"le://localhost/etc/hosts", True),
)


@pytest.mark.parametrize(("index", "text", "expected"), EDGE_CASES)
def test_leak_pattern_edge_cases(index, text, expected):
  assert bool(git_hooks.LEAK_PATTERNS[index].search(text)) is expected


def test_default_deny_set_includes_the_leak_patterns(tmp_path):
  patterns = git_hooks.load_private_patterns(tmp_path / "absent")

  assert patterns == git_hooks.PRIVATE_PATTERNS + git_hooks.LEAK_PATTERNS


def test_staged_and_tracked_scans_apply_the_leak_patterns():
  files = {"notes.md": LEAK_CASES[0][0], "clean.md": LEAK_CASES[0][1]}

  offenders = git_hooks.find_private_matches(
    sorted(files), files.__getitem__,
    git_hooks.load_private_patterns(Path("/nonexistent-patterns")),
  )

  assert offenders == ["notes.md"]


def test_tracked_tree_has_no_leak_pattern_matches():
  """Zero false positives on the current tree is the admission rule."""
  repo = Path(__file__).resolve().parents[1]
  paths = subprocess.run(
    ["git", "ls-files", "-z"], cwd=repo, capture_output=True, check=True
  ).stdout.decode().split("\0")
  paths = [path for path in paths if path and (repo / path).is_file()]

  def read(path: str) -> bytes:
    return (repo / path).read_bytes()

  assert git_hooks.find_private_matches(
    paths, read, git_hooks.LEAK_PATTERNS
  ) == []
