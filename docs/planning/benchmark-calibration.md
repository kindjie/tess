# Benchmark threshold calibration history

Maintainer record of how the CI benchmark ceilings were calibrated. The
adopter-facing snapshot lives in [`docs/performance.md`](../performance.md);
the regeneration and automation policy lives in
[`CONTRIBUTING.md`](../../CONTRIBUTING.md).

Thresholds were recalibrated 2026-07-11 (S11.3) from ten reworked-harness
main-run baseline artifacts (runs 29056942917 through 29167134881, 10
repetitions each, so 60-100 samples per benchmark; per-benchmark CVs
mostly 6-15%). The gates recalibrated in this campaign use twice the
maximum observed time, subject to a 25 ns floor. This replaced the
single-artifact 3x policy. The margin allows for differences between
shared runners. Without the floor, a correct benchmark could fail on a
slower machine. For example, `key/tile_key_2d_u64` took 10.3 ns on an
independent VM against the previous 8 ns ceiling.

The scheduler, ECS, render-delta and fields families initially used
bootstrap ceilings because `tess_bench_ci_baselines` only began collecting
their samples on 2026-07-11. Bootstrap describes how a limit was chosen.
The checker enforces it unless the entry declares `gating: false`.

The audit-2026-07-11 remediation (merged 2026-07-12) de-elided five
storage/block benches whose loops previously compiled away, so their
history has an intended discontinuity at that date -- pre-audit samples
of those benches measure nothing. Those five, the new `parallel/` and
`residency/` families, `storage/world_dirty_chunks_iteration_16k`
(v0.2 SoA-split evidence), and
`path/agent_tick_100_weighted_goal_churn_512x512` (per-agent pathing
dirt) initially used 6x local bootstrap ceilings. Check the individual
manifests for subsequent calibrations.

The SVG snapshot in `docs/assets/benchmark-trends.svg` is a labeled
summary, not the source of truth. Use CI benchmark baseline artifacts
and threshold JSON files for calibration decisions.

The five post-fix fields ceilings were recalibrated 2026-08-11 from ten
distinct successful main-push artifacts: runs 30960083169, 30969382122,
30988093194, 31023163856, 31061625127, 31144301368, 31147152368,
31433526202, 31441445963, and 31444691634. All artifacts reported usable
Ubuntu 24.04 fingerprints and together supplied 100 raw samples per cell.
Applying the standing 2x maximum-observed rule produced 326,214 ns for
`fields/goalset_build_1`, 341,301 ns for `fields/goalset_build_16`, 361,106 ns
for `fields/goalset_build_256`, 352,727 ns for `fields/cache_miss_store`, and
357,455 ns for `fields/cache_eviction`. The fields entries with bootstrap
ceilings also gate.
