# test_git_hooks_test_selection.py

- `tests/test_git_hooks_test_selection.py`: pre-push path classification,
  CTest impact labels and the test catalogue, split from
  `tests/test_git_hooks.py` (shared setup and the isolation-fixture import
  rule are in that file's fragment). New branch topology and destination
  validation live in `tests/test_pre_push_ranges.py`.
- The `tests/agents.d/` gate is an exact bidirectional mirror: missing or
  orphaned fragments, empty bodies, and byte-inexact headings all fail
  against the real tree. The hook-backstop invocation is matched to the
  `tests/test_*.py` glob in both directions, so a new suite cannot disappear
  from CI's enumerated command.
