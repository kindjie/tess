- Fixed the Release, benchmark, example and profiling build and test presets
  to name their configuration, so multi-config generators build and test the
  optimized configuration rather than their default. Every test preset now
  fails when its selection matches no tests, and the `consumer` preset sets
  `TESS_BUILD_DOCS=OFF` so a reused build tree cannot keep requiring Doxygen.
