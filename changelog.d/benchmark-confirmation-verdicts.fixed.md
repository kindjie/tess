- Paired sentinel confirmation now reports `inconclusive`, and confirm mode
  exits nonzero, when an expected sentinel is missing from either binary.
  The default set follows each sentinel's declared `binaries` in
  `bench/sentinels.json`, so a run over `tess_bench_diagnostics` no
  longer expects sentinels built only into `tess_bench`. Pass
  `--allow-unregistered` (or the dispatch workflow's `allow_unregistered`
  input) to compare revisions whose registrations differ on purpose.
  Requested suspects still fail when unavailable. A run that can compare
  nothing, or has fewer rounds than the distribution-free floor
  `1 + log2(1/alpha)`, still writes an `inconclusive` report. The
  sentinel file's `confidence` must lie strictly between 0 and 1. The
  parser refuses errored, skipped and duplicated rows. The JSON report
  keeps the per-round samples of each pass it ran, and the reproduction
  command names the binary that was compared.
- The benchmark change-point detector expects every benchmark from its
  baseline window to appear in the newest candidates. A benchmark that
  stops running is reported as missing coverage unless
  `bench/retired-benchmarks.json` lists it with a reason. With
  `--current-run-id`, which the main-push job now passes, the window
  ends at that run, and a missing or unusable artifact for it reports
  `current-missing`, which fails the advisory job. Alerts group suspects
  by the binary that timed their baselines and give one dispatch per
  binary.
