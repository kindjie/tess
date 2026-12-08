# test_git_hooks_pages_smoke.py

- `tests/test_git_hooks_pages_smoke.py`: the WebGPU Pages smoke contract and
  `tools/wait_for_browser_state.py`, split from `tests/test_git_hooks.py`
  (shared setup and the isolation-fixture import rule are in that file's
  fragment). Only an unavailable adapter may report unsupported; the Pages
  smoke must see SwiftShader compute complete. The DevTools client masks its
  frames, caps fragmented messages, shares one absolute deadline across
  connect, handshake and partial reads, reports a browser exit, and rejects
  code in dataset expressions.
