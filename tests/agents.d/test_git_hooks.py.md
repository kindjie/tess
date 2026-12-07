# test_git_hooks.py

- `tests/test_git_hooks.py`: the local hook and CI backstop checks
  themselves: privacy patterns, conflict markers, token limits, indexed
  content, config-hook probing, noreply email and dependency locks. Workflow
  contracts live in `tests/test_git_hooks_workflows.py`, the WebGPU Pages
  smoke in `tests/test_git_hooks_pages_smoke.py`, and pre-push selection
  and the test catalogue in `tests/test_git_hooks_test_selection.py`.
- These four modules share `tests/git_hooks_test_support.py`, which puts
  `tools/` on `sys.path` and defines the autouse Git-isolation fixture.
  pytest applies that fixture only to modules that import it by name, so
  each of the four must keep that import. (`test_git_hooks_patterns.py`
  is older and does not use the support module.)
- Real installation, interpreter lifetime and Git dispatch coverage live in
  `tests/test_git_hook_install.py`.
- Real-repository tests clear inherited Git local environment variables so hook
  invocation cannot read or modify the caller repository index.

- Both lock wrappers are exercised with their pinned uv versions and common
  Python 3.11 floor/cutoff; Windows-only development dependencies remain.
