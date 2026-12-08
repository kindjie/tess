"""Shared setup for the test_git_hooks*.py modules (not a test module).

Importing this module puts tools/ on sys.path, so the importing module can
then import git_hooks and the other repository tools.

isolate_git_repository_environment is autouse, but pytest applies a fixture
only to modules whose namespace holds it: every test_git_hooks*.py module
must import it by name, or its tests run without the isolation.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))


@pytest.fixture(autouse=True)
def isolate_git_repository_environment(monkeypatch):
  # A hook exports GIT_DIR, GIT_INDEX_FILE and related variables; a test
  # that runs git in a scratch repository would otherwise act on the
  # committing checkout.
  names = subprocess.check_output(
    ["git", "rev-parse", "--local-env-vars"], text=True
  ).splitlines()
  for name in names:
    monkeypatch.delenv(name, raising=False)
