## 2026-12-06 - Long CI run blocks live in tools/ci_* scripts

- `.github/workflows/ci.yml` and `tests/test_git_hooks.py` had reached the
  24,000-token file limit. Ten long `run:` blocks moved verbatim into
  `tools/ci_*.sh` scripts, and one Python heredoc into
  `tools/ci_write_release_evidence.py`. Job ids, names, `needs`, `if`
  conditions, matrices, triggers, permissions, step names and step order
  are unchanged, and each step keeps its `env:` in the workflow.
- The scripts use plain `set -e`, which is what GitHub's default shell
  (`bash -e`) applied to the inline blocks, rather than the repository's
  usual `set -euo pipefail`. Under pipefail the change-point download
  could fail when `head -60` closes its pipe early. The benchmark-history
  publication keeps the `set -euo pipefail` its block already had.
- Workflow-contract tests read a moved block through the step that runs
  it, so the same assertions apply to the script. The failure reporter
  stays inline: it runs no repository code and has no checkout. Composite
  actions and reusable workflows were not used, because reusable
  workflows change check names and a local action needs a checkout first.
- `tests/test_git_hooks.py` was split by topic into four modules that
  share `tests/git_hooks_test_support.py`. Its autouse Git-isolation
  fixture applies only to modules that import it by name.
