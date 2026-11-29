- Fixed fetched GoogleTest and Google Benchmark configuration overwriting a
  parent project's `INSTALL_GTEST`, `gtest_force_shared_crt` and
  `BENCHMARK_ENABLE_*` cache choices when tess tests or benchmarks are enabled
  in an embedding build.
