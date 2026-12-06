- Between releases, `main` now identifies itself as the next development
  version (`1.2.0-dev` after 1.1.0) instead of as the last release. An
  install of a development checkout rejects versioned `find_package`
  requests, as every prerelease does; discover it unversioned or use a
  release tag.
