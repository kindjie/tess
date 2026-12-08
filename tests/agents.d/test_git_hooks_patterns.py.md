# test_git_hooks_patterns.py

- `tests/test_git_hooks_patterns.py`: the network-address and
  token-family deny patterns (`LEAK_PATTERNS` in `tools/git_hooks.py`),
  kept out of `tests/test_git_hooks.py` because that file sat at the
  token limit when they were added. Each pattern has a positive fixture
  and a near miss, built from concatenated fragments so the test file
  never carries the flagged bytes. Edge cases pin octet validation,
  version-like 10/8 numbers, suffix anchoring, case, webhook shapes and
  a bare scheme mention as benign. The default deny set must include
  the patterns, so the staged and tracked scans apply them, and the
  tracked tree must have zero matches: a pattern is admitted only when
  it has no false positive on the current tree.
