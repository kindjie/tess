---
title: C++ Grid Pathfinding and Simulation Benchmarks
description: >-
  Review reproducible tess benchmarks for C++ grid pathfinding, retained
  routes, weighted batches, sparse storage, and deterministic worker scaling.
---

# Performance

tess is performance-first, and CI measures it at three cadences:

- **Pull requests:** no timing check blocks a merge. For code changes that
  touch performance-relevant paths, a paired sentinel run times the base and
  head builds on one runner and reports a verdict in shadow mode only.
  Code changes also build the benchmarks and run their smoke tests; counter
  goldens report drift without gating.
- **Scheduled and manually dispatched runs:** per-benchmark time ceilings
  gate the production benchmark families. Calibrated ceilings sit at twice
  the maximum observed across ten main-branch baseline artifacts, with an
  absolute floor of 25 ns for nanosecond-scale benchmarks; others are still
  bootstrap values awaiting that recalibration. The
  [calibration history][calibration], the threshold manifests' file-level
  comments, and their per-entry notes say which is which. Ceilings this
  generous catch gross regressions, not small ones.
- **Main-branch pushes that change code:** baseline artifacts are collected
  without gating, for calibration and the trend snapshot below.

Exploratory `lab/` families and controlled hardware campaigns are recorded
separately and do not become portable gates without machine-specific
calibration.

For paired A*, route-cache, batch, and distance-field workloads, start with the
[C++ grid pathfinding benchmark comparison](pathfinding-strategy-comparison.md).

Representative single-threaded medians from the benchmark suite:

| Workload | Median |
| --- | ---: |
| A* across an open 512x512 grid, corner to corner (1,022 steps, 1,023 nodes expanded) | 3.46 us |
| The weighted variant of the same query | 3.66 us |
| One warm tick of 100 path agents with retained routes, including a five-field reset of each agent | 353 ns |
| One `weighted_path_batch` plan of 100 near-goal requests on a 512x512 grid | 50.6 us |

| | |
| --- | --- |
| CPU | Apple M3 Max |
| Toolchain | Apple Clang 21.0.0 (`clang-2100.4.1.1`), macOS 27.3, `bench-only` preset (Release) |
| Commit | `993143311b17` ([#367](https://github.com/kindjie/tess/pull/367)) |
| Method | 15 repetitions, 0.5 s minimum per repetition |
| Quality | CV 0.81-1.07%; work counters identical across repetitions |
| Measured | 2026-12-27, developer workstation; no builds or tests running, system indexing active |

The table shows the second of two passes; the first gave medians within
1.3% of it. This page previously gave 2.21 us for the unit search, measured
in August at `6b0f3c22cb66`, and 2.66 us for the weighted search, which has
no retained record. That commit, rebuilt and run on the same day as this
table, takes about 3.6 us for each search: the same as this release for the
unit search and within 4% for the weighted one. The library is therefore
not the cause of the higher figures; the machine or its toolchain changed.
Compare versions only when they are built and measured together.
CI uses separate per-benchmark thresholds.

These workloads use default routing. A separate [seeded weighted search
experiment][seeded-routes] compared the original shortcuts with seeded
route selection on one host. Median retired instructions per query rose
from 24,214 to 50,059 on an open 256×256 unit-cost floor. On a 256-tile
line with one blocker, letting seeded A* choose the detour raised the
count from 24,813 to 326,466. Measure latency separately on your maps.

Memory, not time, but enforced the same way: `examples/sparse_stream.cc`
self-checks a 1,024-chunk world held to a 16-page residency budget — 64x
less resident field storage than the dense equivalent (1 MiB vs 16 KiB
of page data; residency metadata is budgeted separately).

## When the worker pool is worth it

At a fixed world size of 4,096 chunks, work per chunk strongly affected
whether the pool beat serial execution. With fewer chunks, dispatch
overhead and the number of chunks available to each worker also matter.

![Serial versus pool speedup against work per chunk](assets/thread-scaling-crossover.svg)

**At four workers**, on the machine below:

- **The pool won at every measured point from 44.8 ns per chunk up**,
  with speedups of 1.2x at 45 ns, 1.9x at 97 ns and 4.0x for a
  compute-bound chunk.
- **At roughly 12 ns per chunk it loses badly**: a one-tile-per-chunk
  phase runs about 3x *slower* through the pool than serially.
- **The crossover is bracketed, not pinned.** The nearest measured points
  either side are 11.5 ns, which loses, and 44.8 ns, which wins; nothing
  between them was measured, and nothing below 11.5 ns was measured at
  all.

For similar phases, try four workers above about 50 ns per chunk.
Divide serial phase time by chunk count, then compare both executors
on your workload. Other worker counts can have different crossovers.

**Scope.** These are figures from one machine under controlled
conditions, not portable constants.

| | |
| --- | --- |
| CPU | Intel Xeon Platinum 8481C, 2 sockets x 48 cores x 2 threads |
| Topology | 4 NUMA nodes, 105 MiB L3 per socket |
| Instance | `c3-standard-192-metal` |
| Clock | `performance` governor, turbo enabled |
| Memory policy | `numactl --interleave=all` |
| Pinning | a process-wide `taskset` mask of N+1 logical CPUs per point, N workers plus the dispatcher: physical cores were filled before SMT siblings, and the extra CPU was a sibling of a worker's core where one was free; individual threads were not bound |
| Commit | `813dc9d` |
| World | 4096 chunks of 64x64 tiles |
| Method | 20 repetitions per point; speedup against `SerialPhaseExecutor` measured in the same process under the same pinning |
| Measured | 2026-08-04, one campaign |

The governor and the memory policy matter as much as the CPU: without
them the same code on the same machine measures differently, which is
why they are stated rather than assumed. The two-worker results and
those above about 24 workers were too noisy to publish. See the
[August campaign records][august-campaigns] for details.

## Steam Deck baseline

A controlled campaign on a Steam Deck established a handheld baseline at
commit `4a919fbd99a2`. It is a platform characterization, not a comparison
against another revision and not a new CI threshold calibration.

Representative main-suite medians:

| Workload | Median wall time |
| --- | ---: |
| Warm tick, 100 unit-path agents with retained routes, including agent reset | 0.78 us |
| World-edit tick, 100 unit-path agents | 1.33 ms |
| Dirty shared state, 100 weighted agents | 8.63 ms |
| Goal churn, 100 weighted agents | 44.28 ms |
| Chunk compute, serial | 1.86 ms |
| Chunk compute, four-worker pool | 0.49 ms |

The isolated goal-churn case exceeds a 16.7 ms frame budget; the shared-dirty
case does not. These are library workloads, not complete game-frame times.

The pinned scaling sweep shows why worker count must follow granularity:

| Workload | 2 workers | 4 workers | 8 logical CPUs |
| --- | ---: | ---: | ---: |
| Tile touch | 0.58x | 0.70x | 0.86x |
| Chunk fill | 1.36x | 1.48x | 1.43x |
| Chunk compute | 1.96x | 3.42x | 5.97x |

Four workers, one per physical core, are the conservative starting point for
mixed game work. Using all eight SMT threads helps the compute-heavy case but
slightly regresses chunk fill after its four-core peak. Trivial tile-touch work
does not amortize dispatch at any measured width.

| | |
| --- | --- |
| CPU | AMD Custom APU 0932, 4 cores x 2 threads |
| Toolchain | Clang 19.1.7 in the pinned steamrt4 SDK |
| Power | External power, `performance` governor |
| Pinning | Process-wide `taskset` mask of distinct physical cores through width 4; all logical CPUs at 8 |
| Method | 10 repetitions for full suites; 20 per scaling point |
| Quality | Main CV 0.20% median, 1.58% p95; no benchmark errors |
| Thermal | Reported thermal readings at or below 66 C |
| Measured | 2026-08-06, one campaign |

All eight fields PMU runs produced numeric cycles, instructions, cache misses,
branch misses, and matching iteration records. Their IPC ranged from 3.06 to
4.34. Raw `perf stat` process totals include startup and must be normalized by
the paired iteration count; they are attribution evidence, not portable
per-operation thresholds. Two manual-time cache-maintenance cases reached
11.7% and 20.3% CV and need repetition before supporting small-difference
claims. See the [August campaign records][august-campaigns] for the
scaling caveats.

## Trend snapshot

Data from CI run 31147152368 at commit `bd304e7`, collected 2026-08-06
22:13 PDT. It is a point-in-time snapshot, not a live view: it is
regenerated on the triggers listed in [`CONTRIBUTING.md`][contributing],
so between regenerations it lags main by however many commits have landed
since. It was last regenerated on 2026-08-09, before the `v1.0.0-rc.1` and
`v1.0.0` releases.

![Benchmark trend snapshot](assets/benchmark-trends.svg)

| Benchmark | Latest median CPU ns |
| --- | ---: |
| `block/context_iteration_2d` | 260.125 |
| `block/chunk_tile_iteration_2d` | 1708.794 |
| `block/chunk_boundary_scan_2d` | 12244.667 |
| `storage/world_chunks_iteration` | 118.928 |
| `storage/world_dirty_chunks_iteration` | 144.609 |

CI collects baseline artifacts on main-branch pushes that change code; these
medians come from those artifacts. Individual optimization experiments,
rejected ideas, and deferred performance work are recorded in the
[optimization log][optimization-log]; threshold calibration methodology is
recorded in the [calibration history][calibration]. The regeneration
workflow for this page lives in [`CONTRIBUTING.md`][contributing].

[august-campaigns]: https://github.com/kindjie/tess/blob/main/docs/planning/optimization-log-archive-2026-08-09.md
[seeded-routes]: https://github.com/kindjie/tess/blob/22592f117736e574b02c47d0e3126381c7278da5/docs/planning/optimization-log.d/2026-12-22-seeded-direct-routes.md
[optimization-log]: https://github.com/kindjie/tess/blob/main/docs/planning/optimization-log.md
[calibration]: https://github.com/kindjie/tess/blob/main/docs/planning/benchmark-calibration.md
[contributing]: https://github.com/kindjie/tess/blob/main/CONTRIBUTING.md
