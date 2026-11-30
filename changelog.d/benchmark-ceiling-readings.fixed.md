- The benchmark ceiling checker now requires `--repetitions`. Each
  benchmark needs one iteration row per repetition index from 0 to N-1,
  each declaring N repetitions, with a finite positive judged time, one
  time unit, and neither error nor skip status in either of Google
  Benchmark's reporter forms. The gated median is recomputed from those
  rows, and a reported aggregate that disagrees with them fails. A
  passing median no longer hides a failed or fabricated repetition.
  Informational entries get the same checks. Every threshold build
  target passes `TESS_BENCHMARK_GATE_REPETITIONS`.
- The persistence save benchmark now checks the final timed save's
  archive before writing the buffer again: it must load completely and
  round-trip every field, and an untimed repeat must reproduce its bytes.
  The load benchmark checks the fields the timed loads left and an
  untimed repeat's status. Both credit throughput from verified byte
  counts. The field-cache scan benchmarks check their miss, entry and
  eviction totals after timing. None of this adds work to a timed loop.
