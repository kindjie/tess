## 2026-12-03 - Main carries a development version between releases

- After 1.0.0, `main` kept declaring version 1.0.0 while it gained
  unreleased fixes and experimental headers, so a build from `main`
  produced a `version.h` and package that claimed to be the release with
  different contents. `main` now moves to `<next minor>.0-dev` once a
  release tag exists.
- The `dev` prerelease label was chosen over a bare next version. A bare
  `x.y.0` would require a compatibility snapshot for an unreleased minor
  version, and a bare patch bump would predict the kind of the next release.
  The label also makes an install of `main` reject versioned
  `find_package` requests, which is the existing prerelease rule.
- The cost is that the README and the packaging guide on `main` describe the
  development checkout. The stable site is built from the release tag and
  keeps the release wording.
