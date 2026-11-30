- Hardened documentation and benchmark-history publication: the current
  Pages workflow no longer runs on tag pushes, a dispatch resolves the tag
  to one commit that both its build and its storage-branch writer use, and
  that writer runs in the `github-pages` environment. Tags on older commits
  and direct pushes to `gh-pages` still need repository rules. Both
  publishers pass the write token only to their remote git commands instead
  of storing it in `.git/config`, benchmark history stops when its branch
  cannot be queried instead of starting a new one, and the release job
  installs Conan's dependencies from a hash-locked, wheel-only set in a
  fresh Python 3.12 environment.
