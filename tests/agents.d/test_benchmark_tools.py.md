# test_benchmark_tools.py

- `tests/test_benchmark_tools.py`: pins threshold gating, manifest coverage,
  baseline summaries, trend rendering, artifact metadata, and fail-closed
  inputs for the benchmark tools. Every literal name in a gated family must
  have a manifest entry and CI/baseline wiring; extraction includes adjacent
  multiline C++ string literals.
- The two metric cases give `real_time` and `cpu_time` deliberately
  different values, so a tool that reads the wrong field fails rather
  than coincidentally agreeing. The `entry` helper still defaults
  `real_time` to `cpu_time`, which is why every other case here is
  indifferent to the change.
- The renderer's two fail-closed cases assert the specific message,
  not just the exit code. A missing directory and a directory naming
  no benchmarks both exit 1, but only the message distinguishes them:
  asserting the code alone let a mutant that deleted the missing
  directory check survive, because the shared loader then failed for
  the other reason and the test still passed.
- The ceiling checker needs exactly `--repetitions` successful raw
  readings per benchmark, with the pinned reporter's field names
  (`repetitions`, `repetition_index`, `error_occurred`/`error_message`,
  `skipped`/`skip_message`): an errored or skipped row, duplicated
  indices, a wrong declared count, a zero, Boolean or non-finite time,
  mixed units, or a lone median fails, for informational entries too.
  The gated median is recomputed from the rows, so a fabricated
  aggregate fails. A CMake case requires every gate target to pass
  `TESS_BENCHMARK_GATE_REPETITIONS`.
- Trend lines break at a missing reading, at a change of runner
  fingerprint, and around every run of unknown provenance; a boundary
  marker shows each change. Baseline-summary rows name their metric
  and the headroom and floor policy, and unusable numeric options are
  refused before any output.
