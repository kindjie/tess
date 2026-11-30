# test_paired_bench.py

- `tests/test_paired_bench.py`: pins the paired sentinel definitions, source
  map, ABBA orchestration, fail-closed parsing, paired bootstrap, multiple-test
  adjustment, rendering, and suspect-scoped confirmation. Source-map areas
  must equal the performance classifier's sensitive areas, and confirmation
  is capped at 64 benchmark names.
- The default set is the sentinels declaring the compared binary; a
  repository case derives each declaration from `bench/CMakeLists.txt`
  source lists. A comparison missing an expected sentinel on either side
  is `inconclusive` and fails confirm mode unless `--allow-unregistered`
  states that the registration drift is intended; requested suspects
  still fail when unavailable, checked against a real manifest so the
  availability diagnostic, not a manifest error, decides the case. An
  empty overlap and a round count below `1 + log2(1/alpha)` both write
  an `inconclusive` report. The sentinel fixture uses six rounds, the
  floor for one comparison at 95%, and a case records which shipped
  scopes ten rounds can resolve. Reports keep each pass's samples, and
  the reproduction command names the binary that was compared.
