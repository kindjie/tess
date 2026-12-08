# test_git_hooks_workflows.py

- `tests/test_git_hooks_workflows.py`: workflow contracts behind the hook
  backstop, split from `tests/test_git_hooks.py` (shared setup and the
  isolation-fixture import rule are in that file's fragment). The privileged
  CI recovery workflow is the sole action-free workflow; all invoked actions
  remain GitHub-owned and SHA-pinned. The diff-scoped clang-tidy timeout is
  pinned to its large-surface budget. The Dev example-smoke count must match
  the literal executable targets declared by the examples build.
- Release workflow coverage pins an empty CMake compiler launcher on every
  ccache-free job, bounds the three-core Xcode floor build, and requires Conan
  creation in C++20 mode. Release-floor coverage pins the Visual Studio 2022
  runner and requires the MSVC metadata lookup and 19.44 match to fail closed.
  The non-PR failure reporter directly observes every applicable workflow job.
- Release-evidence coverage requires checksummed, retained job logs containing
  actual versions, a provenance workflow-run URL, and explicit expected/pinned
  toolchain identifiers.
- Documentation workflow coverage stamps the selected Doxygen label,
  normalizes the selector before root assembly, and uploads the checked source
  worktree rather than an adjacent unprepared tree.
- Failure-reporter coverage executes the supersession classifier embedded in
  the workflow: a derivative gate-only failure is silent only when a newer
  push run of the same workflow and branch exists. Real job failures,
  timeouts, dispatches, unrelated newer runs, and unconfirmed supersession
  remain reportable.
- Broad compiler floors and calibrated thresholds run weekly/manual; main
  retains per-commit advisory baselines. Release identity and aggregation
  remain mandatory even as automatic cadence changes.
