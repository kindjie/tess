## 2026-11-29 - Benchmark evidence fails closed on incomplete input

- Paired confirmation treats an expected sentinel missing from either
  side as `inconclusive`, not a pass. Expected means declared for the
  compared binary in `bench/sentinels.json`; a test derives each
  declaration from the bench build's source lists.
  `--allow-unregistered` is the explicit opt-in for revisions whose
  registrations differ.
- Paired runs set a floor on rounds from one rule. With n independent
  rounds from a continuous distribution, the sample range covers the
  median with probability 1 - 2^(1-n), so a two-sided level 1 - alpha
  needs n >= 1 + log2(1/alpha), with alpha taken after the Bonferroni
  adjustment in confirm mode. That gives 6 rounds for one comparison at
  95%, 10 for the fourteen shipped sentinels and 12 at the 64-suspect
  cap. Fewer rounds produce an `inconclusive` report. The floor is a
  necessary condition for any distribution-free interval at that level;
  the bootstrap percentile interval reported inside it remains a
  heuristic estimate, not a coverage guarantee.
- Ceiling checks recompute the gated aggregate from validated raw
  repetitions (distinct indices, the declared count, measurement status)
  rather than trusting the reported aggregate, because Google Benchmark
  computes aggregates only over successful runs.
- The change-point expected set is the union of baseline and candidate
  names. Intentional removals are declared in
  `bench/retired-benchmarks.json`, with a reason, rather than inferred
  from absence. The window is anchored to the triggering run.
- Changelog assembly keeps no state between runs. It renders every output
  from one snapshot, installs each with an atomic replace, and removes
  only fragments whose bytes still equal the snapshot. A failure after
  the first install names the replaced files for restoration with git,
  rather than resuming from a journal that could consume an entry it
  never installed.
- Benchmark correctness checks run after timing, so the timed work, its
  history and its ceilings do not change. Where a check cannot observe a
  timed iteration directly, the benchmark states why its untimed repeat
  stands for it. The 128-entry cache benchmark's totals confirm the fill
  state and eviction count, not occupancy at every timed scan.
