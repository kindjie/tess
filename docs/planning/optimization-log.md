# Optimization Log

This document records performance experiments that should remain separate from
architecture docs. Architecture docs describe current behavior; this log
captures hypotheses, benchmark evidence, accepted changes, rejected changes,
and deferred ideas.

Use this log when an optimization is benchmarked, profiled, rejected, or
deferred for scope reasons. Keep entries short and concrete:

- area and date
- hypothesis
- benchmark or profile evidence
- decision
- follow-up conditions, if any

Entries are recorded as one fragment per experiment in
[`optimization-log.d/`](optimization-log.d/) and assembled into this file at
release by [`tools/assemble_changelog.py`](../../tools/assemble_changelog.py).
Do not append here directly: every branch that does conflicts with every
other, and this file is subject to the repository's 24,000-token limit --
which it has now exceeded twice, forcing an archive split each time.

Entries from 2026-08-18 through 2026-08-19 are in
[`optimization-log-archive-2026-08-19.md`](optimization-log-archive-2026-08-19.md);
entries from 2026-08-15 through 2026-08-17 are in
[`optimization-log-archive-2026-08-17.md`](optimization-log-archive-2026-08-17.md);
entries from 2026-08-10 through 2026-08-14 are in
[`optimization-log-archive-2026-08-14.md`](optimization-log-archive-2026-08-14.md);
entries from 2026-08-01 through 2026-08-09 are in
[`optimization-log-archive-2026-08-09.md`](optimization-log-archive-2026-08-09.md);
entries from 2026-07-13 through 2026-07-31 are in
[`optimization-log-archive-2026-07-31.md`](optimization-log-archive-2026-07-31.md);
entries from 2026-07-12 and earlier are in
[`optimization-log-archive-2026-06-07.md`](optimization-log-archive-2026-06-07.md).

## 2026-12-09 - Whole-suite check of the library changes since 1.1.0

**Decision:** no change merged since 1.1.0 raises instructions per
iteration by more than 1% on any shared benchmark. One lab case is about
4% slower in CPU time with fewer instructions; it is recorded here and
left as is.

The check compared unmodified trees at the `v1.1.0` tag (`b3e62779`) and
at `47b7b398`, built with Clang 19.1.7 in Release on a Zen 2 SteamOS
handheld. It covered both benchmark binaries, normal and diagnostics.
User-mode instructions and branches per iteration used the fixed-N total
minus the one-iteration total, divided by N minus one, with the same N
on both sides.

Of 536 shared binary and registration pairs, 532 gave an estimate. The
four others are two manual-time registrations per binary that fix their
own iteration counts; their equal-iteration process totals differ by
less than 0.04%.

| Instructions per iteration | Pairs |
| --- | ---: |
| Within ±1% | 508 |
| Lower by more than 1% | 24 |
| Higher by more than 1% | 0 |

The 24 lower pairs are the joint and PIBT movement lab cases in both
binaries, from -92.6% (`lab/joint_chain_reset_128x128/1024`) to -10.9%
(`lab/pibt_chain_reset_128x128/128`). Four joint scaling registrations
exist only at the head and have no comparison.

CPU timing ran eight interleaved rounds over those 24 pairs and four
unchanged controls; round one was discarded because the governor could
not be pinned. Twenty pairs were faster by more than 3% in every
retained round. `lab/pibt_headon_denied_128x128/256` (normal, -2.56%)
and `/512` (diagnostics, -3.11%) fell short of that criterion.
`lab/pibt_chain_reset_128x128/512` was slower in both binaries, +3.93%
and +4.27%, while its instructions fell 35.7%. Three controls stayed
within ±0.1% by median; one diagnostics control ranged from -10.1% to
+9.4% across rounds, so timing differences in that binary below about
10% rest on the instruction counts, not the clock.

Limits are one device, one session, one compiler and the stock unpinned
governor. The comparison is between full builds, so it combines library,
benchmark-source and layout effects. GCC was not scanned.

## 2026-12-09 - Cost of unconditional precondition checks

**Decision: rejected.** The `fail_fast` checks stay unconditional.

The experiment compared `47b7b398` with a Clang 19.1.7 Release build whose
inline `fail_fast` body was `__builtin_unreachable()`. It ran on a Zen 2
SteamOS handheld. The unchecked compiler can remove the branch and assume
every precondition holds, so the instruction reduction is an upper bound
for a simple check opt-out.

User-mode instructions per iteration used the fixed-N total minus the
one-iteration total, divided by N minus one. Two checked captures
bracketed each unchecked capture. Two registrations exceeded 0.1%
checked-to-checked variation and two enforce fixed iteration counts.
Of 275 registrations, 271 were usable. The median was effectively 0%
and P10 was -0.29%. The largest reduction was -8.24%
(`scheduler/resumable_work_step`). Across the six scheduler cases, the
full range was -8.24% to -1.02% and P10 to P90 was -7.91% to -1.59%.
`storage/world_dirty_mark_clear` rose from 34 to 70 instructions.

CPU timing ran seven interleaved rounds with three repetitions per side
for the fifteen largest instruction reductions and five controls. Round
one was dropped because short checked-side controls ran about 30% slower
on the unpinned governor. The remaining columns give each side's median
CPU time and the median and range of the six paired percentage changes.

| Benchmark | Checked ns | Unchecked ns | Paired change | Paired range |
| --- | ---: | ---: | ---: | ---: |
| `scheduler/auto_exec_tick` | 2380.7 | 1841.3 | -22.71% | -22.86% to -22.34% |
| `scheduler/dirty_trigger` | 66.8 | 62.6 | -6.33% | -7.23% to -5.47% |
| `scheduler/cadence_dispatch_100` | 785.2 | 759.9 | -3.42% | -4.02% to -2.83% |
| `maintenance/chunk_dirty/mixed/coalescing/64/4096` | 106604.0 | 103932.0 | -2.53% | -3.19% to -1.67% |

Three controls had paired medians within ±0.2%. The navigation control
was +0.78%, and `topology/area_lookup` was +1.49% despite effectively
equal instruction counts. The latter is consistent with code placement.
Effects below about 2% are not attributable on this run.

Follow-up: profile `scheduler/auto_exec_tick` in normal builds. The
unchecked build saved about 0.54 µs per tick in this fixture. This
evidence is from one unpinned device and run day.

## 2026-12-09 - Joint movement admission on Linux x86-64

The four standalone workloads from the 2026-12-06 joint-admission
scaling experiment ran on a Zen 2 handheld under SteamOS. The SDK
supplied Clang 19.1.7 and GCC 14.2. The probe used
`-std=c++20 -O2 -DNDEBUG`. Each comparison used `40471f39` before and
`47b7b398` after. The benchmark builds used the same post-change fixture
source on both sides.

All 24 probe comparisons were faster after the change. The handheld
speedup was smaller than the published Mac speedup in every probe cell.
For 65,536 shuffled agents, Clang measured about 47× on the handheld
and 138× on the Mac. At 32,768 agents, the handheld still reduced
convoy and blocked-queue steps from tens of seconds to a few milliseconds.

Times are median milliseconds per step. Ratios are pre/post.

| Workload | Agents | Clang 19 pre → post (ratio) | GCC 14 pre → post (ratio) | Mac ratio |
| --- | ---: | ---: | ---: | ---: |
| Scattered, shuffled | 1,024 | 0.3512 → 0.1143 (3.07×) | 0.2933 → 0.0902 (3.25×) | 9.00× |
| Scattered, shuffled | 8,192 | 17.7244 → 1.2859 (13.78×) | 13.3536 → 1.0580 (12.62×) | 25.46× |
| Scattered, shuffled | 65,536 | 773.3308 → 16.2853 (47.49×) | 823.5504 → 18.1076 (45.48×) | 137.77× |
| Scattered, key order | 1,024 | 0.0564 → 0.0349 (1.62×) | 0.0611 → 0.0505 (1.21×) | 2.07× |
| Scattered, key order | 8,192 | 0.7715 → 0.4277 (1.80×) | 0.8334 → 0.5924 (1.41×) | 3.56× |
| Scattered, key order | 65,536 | 20.3453 → 7.2407 (2.81×) | 19.3564 → 8.6478 (2.24×) | 9.28× |
| Moving convoy, tail first | 1,024 | 14.0929 → 0.1303 (108.16×) | 9.4706 → 0.0941 (100.64×) | 243.92× |
| Moving convoy, tail first | 8,192 | 818.5398 → 1.1420 (716.76×) | 1396.9116 → 0.7980 (1750.52×) | 2275.74× |
| Moving convoy, tail first | 32,768 | 15489.8457 → 3.8791 (3993.15×) | 23636.4963 → 3.8964 (6066.24×) | 9656.42× |
| Blocked queue, head first | 1,024 | 14.7980 → 0.0538 (275.06×) | 10.0337 → 0.0699 (143.54×) | 277.83× |
| Blocked queue, head first | 8,192 | 1185.6762 → 0.4974 (2383.75×) | 1454.5091 → 0.6176 (2355.10×) | 2541.07× |
| Blocked queue, head first | 32,768 | 21536.1521 → 2.4010 (8969.66×) | 24053.3574 → 2.7993 (8592.63×) | 11107.69× |

Fitting log time against log agent count at the three measured sizes
gives the following time multiplier per doubling. The shuffled, convoy
and blocked workloads still move from roughly 4× toward 2× under both
compilers. The already ordered workload starts closer to linear.

| Workload | Clang 19 pre → post | GCC 14 pre → post | Mac pre → post at same sizes |
| --- | ---: | ---: | ---: |
| Scattered, shuffled | 3.61× → 2.29× | 3.76× → 2.42× | 3.92× → 2.49× |
| Scattered, key order | 2.67× → 2.43× | 2.61× → 2.36× | 2.80× → 2.18× |
| Moving convoy, tail first | 4.04× → 1.98× | 4.82× → 2.10× | 4.49× → 2.15× |
| Blocked queue, head first | 4.29× → 2.13× | 4.78× → 2.09× | 4.46× → 2.13× |

The lab comparison used seven interleaved rounds with three replicates
per side and Release `-O3 -DNDEBUG`. These are pre/post median CPU-time
ratios. A dash means the comparison was unavailable.

| Lab benchmark | Clang 19 | GCC 14 | Published Mac |
| --- | ---: | ---: | ---: |
| `lab/joint_headon_denied_128x128/64` | 1.40× | — | 1.28× |
| `lab/joint_headon_denied_128x128/256` | 2.45× | — | 2.81× |
| `lab/joint_headon_denied_128x128/512` | 2.46× | — | 4.22× |
| `lab/joint_chain_reset_128x128/128` | 8.64× | — | 14.25× |
| `lab/joint_chain_reset_128x128/512` | 9.48× | — | 15.16× |
| `lab/joint_chain_reset_128x128/1024` | 8.57× | — | 17.27× |
| `lab/joint_scattered_shuffled_1024x1024/4096` | 8.46× | — | — |
| `lab/joint_scattered_shuffled_1024x1024/16384` | 23.72× | — | — |
| `lab/joint_single_file_tail_first_32768x8/4096` | 488.82× | — | — |
| `lab/joint_single_file_tail_first_32768x8/16384` | 2103.76× | — | — |
| `lab/pibt_headon_denied_128x128/64` | 1.31× | 1.12× | — |
| `lab/pibt_headon_denied_128x128/256` | 1.03× | 1.46× | — |
| `lab/pibt_headon_denied_128x128/512` | 1.04× | 1.41× | — |
| `lab/pibt_chain_reset_128x128/128` | 1.29× | 1.06× | — |
| `lab/pibt_chain_reset_128x128/512` | 0.96× | 1.24× | — |
| `lab/pibt_chain_reset_128x128/1024` | 1.20× | 1.44× | — |

Clang's `lab/pibt_chain_reset_128x128/512` was the one slower lab case,
at +3.6% CPU time, even as its instruction count fell from 1.53 million
to 0.98 million per iteration. All six comparable GCC PIBT cases were
faster. The original GCC joint-movement lab runs triggered the mutable
benchmark-barrier miscompile described in the 2026-12-09 GCC barrier
record, so those timings are excluded. The standalone movement counts
agreed across revisions in every cell.

Limits are one device, one session, external power and the stock
unpinned governor. The slowest pre-change line cases used three timed
steps after warm-up. Scattered fixtures use standard-library random
distributions and shuffling, which produced different movement counts
on the two platforms. The scaling fits summarize the measured sizes.

## 2026-12-09 - GCC 14 benchmark result barrier

The optimized GCC 14.2 build failed joint-movement lab self-checks that
passed under Clang 19. The reported denied-swap or advanced count was
wrong, while agent positions, destination occupancy and the other counts
were correct. The pattern occurred on both sides of the admission change,
with a different set of failing registrations. Direct fixture calls and
50 movement tests passed under GCC in Release.

The pinned Google Benchmark small-scalar overload uses a mutable
`+m,r` asm operand. With a member of an aggregate reassigned in a loop,
GCC scalar replacement can split the memory input and output into
different locations. The empty asm leaves the output slot unwritten,
and the self-check reads it. Disabling tree scalar replacement made
the original lab benchmarks pass.

A dependency-free reproduction is a three-word result returned by a
no-inline function. Reassign it inside a loop, put the checked field
through `asm volatile("" : "+m,r"(result.checked) : : "memory")`, then
read that field after the loop. With an expected value of 64, GCC 14.2
read 0 at `-O1`, `-O2` and `-O3`. GCC `-O0`, Clang `-O3` and
GCC `-O3 -fno-tree-sra` read 64. Passing a disposable scalar copy also
read 64.

Benchmark barriers now use copies for the 37 small scalar member
operands. The whole-suite smoke also exposed a checked pointer passed
through a mutable barrier in the stale field-product-cache benchmark
under GCC, along with locally stored counts in render-delta, scheduler
and ECS checks. Each barrier now takes a disposable copy. The checks
still read the result produced by the operation. These nine further
failures were not reduced to separate reproductions; each failed with
the lvalue and passed with the copy, which also shows the library
returned the expected value in every case.

The source check in `tests/test_workload_matrix.py` rejects the member
form only. A plain local read after its own barrier is not detected
statically; the optimized GCC one-iteration pass below is what finds it.

On a Zen 2 SteamOS handheld, the pinned SDK built the patched
`tess_bench` in Release with GCC 14.2 and Clang 19.1.7. Both runs
reported all 275 registered cases without errors, including all ten
joint-movement registrations. The smoke used `--benchmark_min_time=1x`.
Two manual-time registrations use their configured counts of 2,000
and 1,000. The registration list is unchanged. The source convention
check also passed.

The benchmark CI lanes use Clang. GCC 14 builds and tests in CI use
Debug presets, so the optimized GCC benchmark behavior fell outside
those lanes.

## 2026-12-09 - Inlining cliff in the per-chunk dirty merge

**Decision: accepted.** `detail::meta_mark_dirty` and the always-resident
`World::mark_dirty` are forced inline. Every precondition check stays.

The unchecked-preconditions experiment of the same day left
`scheduler/auto_exec_tick` unexplained: removing the checks saved 7.6% of
its instructions and 23% of its time, far more than the checks execute.
This follow-up used the same Zen 2 SteamOS handheld, Release builds of
`79b4db84` under Clang 19.1.7 and GCC 14.2, and the same subtraction of
a one-iteration run for user-mode instructions and branches per
iteration.

The tick merges the dirty marks of 64 chunks. Each merge calls
`World::mark_dirty`, which forwards to `meta_mark_dirty`. Clang's inline
remarks cost that helper at 325 against a threshold of 325 with the
`ContentVersion` overflow check in its body, and at 280 without it. Left
out of line, each chunk paid a call, six saved registers and a 48-byte
`Box3` copied through the stack. Marking `fail_fast` cold and noinline,
or the overflow branch unlikely, changed none of the six scheduler
counts.

Instructions / branches per iteration under Clang 19:

| Variant | `scheduler/auto_exec_tick` | `storage/world_dirty_mark_clear` |
| --- | ---: | ---: |
| Before | 23,745 / 2,117 | 34 / 5 |
| Helper forced inline | 22,281 / 2,052 | 76 / 8 |
| `Box3` passed by reference | 23,430 / 2,117 | 60 / 8 |
| Forced at the merge call site only | 22,281 / 2,052 | 34 / 5 |
| Helper and `World::mark_dirty` forced | 22,281 / 2,052 | 34 / 5 |
| Checks removed | 21,945 / 1,982 | 70 / 7 |

Forcing the helper alone moved the cliff up: `World::mark_dirty` then
went out of line in the mark-and-clear loop. Forcing both keeps that
loop as it was. The call-site variant measured the same and needed a
friend declaration in `World`. The accepted change is two attributes and
adds 784 bytes to the 2.5 MB text section of the benchmark binary.

Of 275 registrations, 273 gave subtracted counts with both functions
forced. The tick was the only one to move by more than 1% in
instructions (-6.17%, branches -3.07%). Under GCC 14.2 the tick went
from 23,567 to 23,250 instructions (-1.35%) and from 2,552 to 2,488
branches. The other five scheduler cases,
`storage/world_dirty_mark_clear` and
`storage/world_dirty_chunks_iteration` kept their GCC counts.

CPU time for the accepted source under Clang 19, ten interleaved rounds
with the first dropped, as each side's median and the median and range
of the nine paired changes:

| Benchmark | Before ns | After ns | Paired change | Paired range |
| --- | ---: | ---: | ---: | ---: |
| `scheduler/auto_exec_tick` | 2388.0 | 1856.0 | -22.29% | -22.39% to -22.07% |
| `scheduler/cadence_dispatch_100` | 790.7 | 781.3 | -1.25% | -1.52% to +0.04% |
| `scheduler/dirty_trigger` | 64.2 | 67.1 | +4.53% | +4.04% to +5.59% |
| `scheduler/empty_tick` | 29.7 | 29.7 | +0.08% | -0.40% to +1.06% |
| `scheduler/event_trigger` | 16.6 | 16.6 | -0.35% | -1.54% to +1.02% |
| `scheduler/resumable_work_step` | 27.2 | 27.1 | -0.05% | -0.84% to +2.14% |

Four controls outside the scheduler had paired medians within ±0.04%.
`scheduler/dirty_trigger` is about 3 ns slower at identical instruction
and branch counts, and rose by 2.9% and 4.2% in the two other variants
that were timed. That is consistent with code placement, and it is
recorded here and left as is.

Limits: one unpinned device and run day. Arm and MSVC were not measured;
MSVC uses `__forceinline` and is covered by the build only. GCC was
counted for eight registrations and not timed.

## 2026-12-06 - Joint movement admission cost versus agent count

A standalone probe called `advance_path_agents_with_joint_movement` for
one step under `SwapPolicy::Forbid` on a 1024x1024 grid and a 131072x8
strip. The original counter runs isolated four terms whose work count
quadrupled per doubling of agents. They were occupant-index insertion sort
(inversions between span order and tile-key order), sorted-vector claim
insertion (shifting later claims), chain propagation (a span sweep per link
of a tail-first convoy), and cycle discovery (revisiting blocked prefixes
and clearing an N-byte array per start).

Fresh uninstrumented timings used AppleClang 21 on arm64 with
`-std=c++20 -O2 -DNDEBUG`. The probe reserved scratch once, warmed up, and
took the median of 3–9 steps per workload and size with reset outside the
timed interval. The two-credit runs shared a loaded host. One-minute load
averages ranged from 6.31 to 11.49 around the original run and were 11.21
around the final run. Times are in milliseconds per step.

| Workload | Agents | Original | Final |
| --- | ---: | ---: | ---: |
| Scattered, shuffled | 1,024 | 0.2251 | 0.0250 |
| Scattered, shuffled | 8,192 | 11.5709 | 0.4545 |
| Scattered, shuffled | 65,536 | 818.7493 | 5.9428 |
| Scattered, key order | 1,024 | 0.0403 | 0.0195 |
| Scattered, key order | 8,192 | 0.6089 | 0.1712 |
| Scattered, key order | 65,536 | 19.2460 | 2.0743 |
| Moving convoy, tail first | 1,024 | 7.6103 | 0.0312 |
| Moving convoy, tail first | 8,192 | 662.0132 | 0.2909 |
| Moving convoy, tail first | 32,768 | 13,929.3905 | 1.4425 |
| Blocked queue, head first | 1,024 | 6.5013 | 0.0234 |
| Blocked queue, head first | 8,192 | 577.3310 | 0.2272 |
| Blocked queue, head first | 32,768 | 11,497.5652 | 1.0351 |

A log-log fit over all measured doublings gives the following slopes and
implied time multipliers per doubling.

| Workload | Original slope (multiplier) | Final slope (multiplier) |
| --- | ---: | ---: |
| Scattered, shuffled | 1.97 (3.91x) | 1.35 (2.56x) |
| Scattered, key order | 1.47 (2.76x) | 1.15 (2.22x) |
| Moving convoy, tail first | 2.17 (4.50x) | 1.10 (2.15x) |
| Blocked queue, head first | 2.16 (4.47x) | 1.07 (2.10x) |

Stage A accepted. The sorted occupant pairs preserve key lookup, the
open-addressed claim set preserves membership, and cycle discovery
visits each pending agent at most once. An earlier walk follows the same
successors and already handles any cycle on that suffix.

Stage B accepted. The ready heap orders waiters by sweep and span index.
A waiter after its vacating occupant runs in that occupant's sweep.
A waiter before it first becomes eligible in the next sweep. The heap
therefore preserves contention and admission order. Both stages were
checked independently against the original, with zero differences in the
complete output streams for 27,648 joint and 4,608 PIBT cases per stage.
The cases cover agent states, stats, observer sequences and occupancy.
Allocation tests cover the first reserved pass and subsequent reuse.

Three interleaved runs of each existing lab benchmark used the bench
preset's Release compile flags and the same benchmark source and library on
both sides. Median CPU times for denied head-ons at 64/256/512 pairs
changed from 4.07/43.30/154.71 us to 3.17/15.43/36.70 us. Chain reset at
128/512/1,024 agents changed from 59.98/361.70/898.44 us to
4.21/23.86/52.01 us.

Limits apply to one loaded host, single-step timings, and no path planning.
The exponents summarize the measured range. Hash probes have expected
constant cost at the chosen load factor, and scratch grows linearly.
No Linux, GCC, or MSVC timing was measured.

## 2026-12-05 - Whole-suite check of the 1.1.0 library changes

**Decision:** two slowdowns the audit fixes left under one compiler were
removed before the 1.1.0 release (#343). The remaining measured costs are
accepted.

Two measurements compared the library before the audit fixes (the merge
base of the fix change) with the 1.1.0 contents as first prepared. The
benchmark sources are identical on both sides.

**Hosted paired runs.** `paired-bench.yml` in confirm mode over fifteen
benchmarks on the simulation, scheduler, maintenance and render-baseline
paths that the earlier runs had not selected.

- `path/agent_tick_100_unit_clean_512x512` +3.3% [+3.0%, +4.0%], about
  15 ns on 467 ns; `scheduler/auto_exec_tick` +1.9% [+1.4%, +2.4%], about
  28 ns. Both are below the tool's materiality floor.
- `maintenance/dense/fifo/512` -9.1% and `maintenance/sparse/coalescing/256`
  -5.7%.
- The joint-movement, PIBT, unit-tick-with-edit, cadence and render-delta
  benchmarks moved by less than 1%, with intervals that span zero.

**Steam Deck whole-suite scan.** Clang 19.1.7 in the Steam Runtime 4 SDK
image, built and run on the device (Zen 2). Every registered benchmark in
`tess_bench` (271, five alternating rounds) and `tess_bench_diagnostics`
(265, two rounds) ran with `--benchmark_min_time=0.2s`. A benchmark counts
as changed when every round's ratio is beyond 3% in one direction. The CPU
governor was not pinned; the device refused the unattended request.
User-mode instruction counts for a fixed iteration count
(`perf stat -e instructions:u`) separated code costs from timing effects;
they repeat to about five digits.

- Faster in both binaries, 29 benchmarks, among them the field cache
  family by 26% to 36%, the 512x512 goal-set and product builds by 29% to
  73%, the cached portal segment by 51% to 53%, and the FIFO and
  coalescing maintenance schedulers by 8% to 21%.
- Slower in both binaries: the two shared distance-field batches
  (`path/distance_field_batch_100_shared_room_portals_512x512` +6.3% and
  +6.7%, its sparse form +5.3% and +6.3%) and the two portal product
  replays (+3.5% to +4.2%, about 0.8 ns on 20 ns).
- `fields/goalset_build_256` read +10.8% in one binary and -1.4% in the
  other, and was first read as a code-placement effect. Its instruction
  count was 9.4% higher in both binaries, so it was a real cost.
- Other one-binary movements, some in opposite directions
  (`storage/world_dirty_chunks_iteration` +37% and -34%). The two storage
  iteration benchmarks and two weighted agent ticks had instruction counts
  equal to within 0.01% before and after, so these are code placement.

**The distance-field read (removed).** The batch is one field build and
100 `distance_field_path` reads. The audit fixes added a size check to the
reader's preconditions. With one more early return ahead of the walk
loop, Clang 19 treated the loop's path append as a cold call site
(`-Rpass-missed=inline`: cost 220, threshold 45 instead of 250) and
stopped inlining it, which cost a call per path node. It was the only
call site in the `tess_bench.cc` translation unit that lost inlining.
Marking the check no-inline or moving it to its own statement did not
help. Moving the walk into its own function did: instructions for 200
iterations of the room-portals batch were 13.517e9 before the audit
fixes, 13.999e9 after them and 13.492e9 with the split, and the batches
timed within 0.6% of their figures before the audit fixes. The check
stays.

**The product build (removed).** The dense field-product builders called
`add_chunk`, which scans the recorded chunks for a duplicate, once per
flooded tile. The audit fixes changed that scan to start from the newest
entry, which made builds from few goals cheaper and
`fields/goalset_build_256`, whose flood alternates between chunks,
dearer. The builders now test a per-chunk mark. Instructions before the
audit fixes, after them and with the mark: `fields/goalset_build_256`
(5000 iterations) 8.010e9, 8.763e9, 4.592e9;
`fields/goalset_build_16_512x512` (20 iterations) 54.389e9, 10.855e9,
0.752e9. Hosted paired runs against the first-prepared contents measured
`fields/goalset_build_256` -62.7% [-62.8%, -62.2%] and the 512x512 build
-91.3%; the hosted runners had not shown the 256-goal slowdown (-3.9%
across the audit fixes).

**Accepted.** The two portal product replays stay about 4% slower than
before the audit fixes: six instructions per replay for the checks the
fixes added, on a 20 ns read.

**Scan of the release contents.** The whole-suite scan was repeated on
2026-12-06 against the contents that were tagged (five and three rounds).
Thirty-one benchmarks were faster in both binaries. Slower in both were
the two portal product replays and
`storage/world_dirty_chunks_iteration_16k`. Apart from the two replays,
whose cost is accepted above, every benchmark slower in every round in
either binary had instruction counts within 0.01% before and after,
except `ecs/index_move` at +0.65%: one compare and branch per move, from the
source check in `TileOccupancyIndex::move` that the audit fixes promoted
from a debug assertion to a check in every build. It timed +1.7% in one
binary and +24% in the other (about 3 ns on 13 ns) for the same added
instruction, and is accepted.

**Method note.** A movement in one binary and not the other is not
evidence of code placement by itself: `fields/goalset_build_256` looked
like that and was real. Counting instructions for a fixed iteration count
decides it in seconds.

Not done: a pinned-governor run, and a second Clang version or GCC on the
device.

## 2026-11-29 - Hot-path cost of the audit fixes

**Decision:** accept the measured costs below. Two regressions found by
the measurements were removed before merging; one small residual is
accepted without an explanation.

Method: `paired-bench.yml` dispatched in confirm mode on hosted runners,
head against the merge base, interleaved rounds on one host per run, with
suspects chosen from the benchmarks on the changed paths. Five runs; the
figures are median paired differences with the run's adjusted interval.
No ceiling or baseline was recalibrated.

Accepted:

- **Residency check in every sparse accessor.** `residency/resident_lookup`
  +0.3% and -0.0% in two runs (2 to 3 ns); the sparse resident weighted
  batch planner +0.9% to +1.4%. This is the price of stopping instead of
  indexing with an absent slot.
- **Dependency capture per chunk crossing.** Cached segments record a
  chunk when the path enters it instead of once per tile:
  `path/weighted_portal_segment_cache_room_portals_512x512` -47%, its
  batch form -3.4% to -3.8%.
- **Region graph.** Build flat; single-chunk update -0.9% and -6.0%.

Found and removed:

- **Per-dependency bounds check in dense validation.** The first fix
  checked each recorded key against the world's chunk count.
  `path/field_product_cache_hit_replay_room_portals_512x512` read +1.5%.
  Recording one past the largest key at capture and checking it once per
  call brought that to +0.1% and +0.2%.
- **Two call sites for the commit observer.** Settling an arrival before
  notifying the observer was written as two calls in the advance loops.
  `ecs/tick_raw_span_1k` read +8.4% [+8.4%, +8.6%], the 10k form +5.8%,
  `ecs/tick_entt_1k` +4.2%. With one call site: +1.9%, -1.3% and -0.2%.

Residual, accepted:

- `path/weighted_field_product_replay_open_512x512` stays +2.4% to +2.6%
  (about 200 ns on 8 µs) after the bounds-check change. The cause was not
  isolated.
- `ecs/tick_raw_span_1k` +1.9% [+1.6%, +2.3%] (about 0.5 ns per agent).
- `ecs/tick_entt_10k` read between +0.3% and +5.6% across runs, and -2.0%
  [-3.9%, -1.5%] in a control run whose head changed nothing on its path.
  That spread is this benchmark's run-to-run variation on hosted runners,
  not evidence either way.

Not measured: local quiet-machine timings, and any benchmark outside the
selected suspects other than the standing sentinel set.

## 2026-10-09 - Composable navigation scale qualification workloads

**Decision:** keep the exact Dijkstra baseline and the advisory status of
`lab/navigation/`; add the `scale_*` cells as the qualification fixture that
future hierarchical-cache or admission work must beat on controlled hardware.
No timing threshold is set, no paired baseline is claimed, and the directory
stays unrepresented in paired sentinels.

The earlier composed workload compared full routes against cost-only reads.
The new cells extract complete ordered transitions in both cases. Equivalence
here means: for the same requests, both cases extract complete, legal,
oracle-optimal ordered transitions with equal per-request cost; they often
follow different equal-cost paths.
One heterogeneous composition joins a 32x32 unit yard (16x16 chunks, scale
4, pillar obstacles), a 32x32 weighted rubble grid with diagonal steps (8x8
chunks, scale 1, hashed weights with about 10% blocked), a fully resident
16x16 sparse cellar (8x8 chunks, scale 3, one wall with two gaps) and a
64-node directed road graph (ring, chords, one cheaper parallel edge, one
blocked edge) through 41 directed attachments with asymmetric costs and one
blocked parallel seam: 2368 positions, 2199 legal states. Limits are
{2560, 16384, 2560} except the refusal cells. Populations are 32/256/1024
requests over 4/16/64 distinct goals, request i targeting goal i mod goals,
drawn by a fixed generator over all legal states.

An independent oracle materializes the authored edges from coordinate
arithmetic and the documented cost rules (destination entry cost times step
multiplier times scale; diagonals need both corners clear; grid edge ids are
the geometric candidate ordinals) and runs an array/heap Dijkstra per goal
outside every timed loop. After timing, every route and every guidance walk
is re-extracted and checked step by step for chaining, original endpoints,
id, key, cost, legal availability, seam flag, termination at the goal and
total cost, and every shared field is checked label by label against the
oracle distances. The timed consumption folds each transition and request
total into an order-sensitive hash that must equal the checked pass's fold,
so a timed loop that skips or shortens extraction aborts. Five compiled
mutants were rejected by that pass while the unmodified source passed:
shortened timed walk, skipped timed route extraction, remaining cost consumed
as step cost, grid edge ids offset by 10000, and exported downstream costs
off by one.

Deterministic counters (independent of timing): repeated routes used
236,015 / 2,172,853 / 7,952,619 work items for 32/256/1024 requests and
extracted 1,180 / 9,561 / 39,785 transitions; shared guidance used 75,847 /
303,594 / 1,214,736 for 4/16/64 fields and its walks extracted 1,178 / 9,561
/ 39,782 transitions. Per-request costs are equal and oracle-optimal in both
cases, but a request-by-request comparison shows 19 of 32, 135 of 256 and
619 of 1024 requests following different equal-cost paths (449 / 2,116 /
10,398 positional transition mismatches, zero cost mismatches). Logical
retained payload was 844,416 / 3,377,664 / 13,510,656 bytes for the fields
versus a peak of 5,312 to 6,336 bytes for one retained route at a time.
Admission refusal under {256, 256, 256} spent 42,972 work items on 32 routes
plus one field and published no partial product; on an open 256x256 unit
grid, the corner-to-corner route needed 392,960 work items with room for
65,536 labels, while a 4,096-label cap refused after 23,860. Both refusal
cells assert that refusal work stays under a bound derived from the
configured limits and a conservative degree cap (186,021 and 40,965
items, 4.3x and 1.7x the observed refusal work), so a refusal that
approached a full search would fail the benchmark.
Cold cells also time release of the previous iteration's retained snapshot
and fields; the phase cells partition the cold cells without double counting,
with production route reconstruction inside the query phase.

Allocator counts from the diagnostics hooks (an allocator measurement, not
payload and not process RSS): a cold 32-request route cell made 37,825
allocations totalling 22.6 MB, about 0.7 MB per route query, dominated by the
reserved frontier and route ceilings; the cold 32-request shared cell made
18,156 allocations totalling 3.9 MB. Warm walks and extraction allocate
nothing. The hooks subtract nothing for an unsized delete, so peak and
retained live bytes are upper bounds; on this host's AppleClang 21 they equal
the cumulative total because the compiler does not enable sized deallocation
by default, whereas GCC and upstream Clang 19 and later do. With
`-fsized-deallocation` added to the diagnostics build for this measurement
(for example through `CMAKE_CXX_FLAGS` when configuring the `bench` preset,
then running `tess_bench_diagnostics` on `^lab/navigation/scale_`), peak live
bytes were at most 0.87 MB for route cells at every population (one query's
reservations) against at most 1.8 / 5.2 / 18.7 MB for shared cells, whose
retained fields were at most 1.16 / 4.5 / 18.1 MB against 0.84 / 3.4 / 13.5
MB of logical payload; the prepared snapshot and worlds retain about 32 KB.
The shared_replace cell releases its stale fields inside the scope by design,
so the hook's clamp drops the replacement snapshot's 32 KB from its retained
figure (4,505,344 bytes against 4,537,728 for the cold shared cell).

Timings were collected in a single unrepeated run on a 16-core host at load
averages between 87 and 159; per-iteration CPU means ranged from about 27 ms
(32 cold routes) to 0.87 s (1024 cold routes, one iteration) against 9 ms to
141 ms for the shared cells, and warm walks took 45 us to 2.8 ms. These
numbers are inconclusive for performance.

**Deferred:** controlled paired timing of the unchanged standalone grid
sentinels and of these cells on an idle host. The heterogeneous composition
was not scaled in world size: every composition cell uses the same 2,368
positions and only the request and goal counts grow, and the comparison of
repeated routes with shared guidance exists only at that one geometry. World
size scales only in the single-grid, single-request admission cells. Also
deferred: larger worlds than 256x256, chunk-eviction residency states,
hierarchical or cached guidance, and downstream journey execution.

## 2026-10-08 - Exact composable navigation baseline

**Decision:** retain exact resumable Dijkstra as the experimental correctness
baseline. Defer hierarchical caches until representative composed-world
measurements demonstrate their need. No timing acceptance threshold is set by
this screening run.

The new advisory workloads use an explicit 256-node graph with 510 directed
edges. Route end-to-end includes graph/snapshot preparation and a retained
255-transition route. Shared-goal construction includes preparation, retained
reverse guidance and 256 reads. Checked results were cost 255 and guidance
cost sum 32640, respectively. Query counters were 1408 / 1284 work items and
16320 / 24576 logical payload bytes; these exclude shared snapshot storage and
allocator overhead.

Three short repetitions on an Apple Silicon development machine produced CPU
medians of approximately 218 / 240 microseconds. Concurrent load exceeded the
available CPU count substantially; elapsed medians were approximately 1.8 /
3.2 milliseconds. These measurements are **inconclusive for performance** and
are not release or downstream scale qualification.

Unchanged standalone diagonal, hex and stair-provider workloads were compiled
against the fetched baseline and the experimental checkout with the same
compiler/options. Their cost, expanded-node and path-node counters matched
exactly across three repetitions. Contended CPU medians were approximately
27.7 / 26.0, 30.8 / 30.7 and 2989 / 2981 microseconds (baseline / candidate).
No regression or improvement claim follows from those short timings.

A second workload joins two native 16x16 grids with different field schemas
and costs through a two-node directed graph and zero-cost connections. Both
cases include one snapshot preparation and 32 requests to one destination.
Sixteen unique origins are each requested twice. Independent Manhattan
arithmetic gives an aggregate cost of 2800 in both cases. Routes materialize
full paths while the shared case reads only starting costs from its field;
this compares remaining-cost answers, not equal journey extraction/execution.
Repeated routes used 97280 deterministic work items; shared guidance
used 3474. Those counts exclude setup and guidance lookup work.
Peak logical retained payload was 4032 bytes for one route at a time
versus 49344 bytes for the shared field. These counters demonstrate reuse on
this small uniform fixture, not whole-process memory or city-scale behavior.
Warnings-as-errors compilation and all benchmark correctness checks passed.

Three short repetitions gave CPU medians approximately 8.86 ms / 0.247 ms
for repeated routes / shared guidance. Load averages remained above 76; these
are still advisory screening timings, not a calibrated speedup claim.

**Deferred:** controlled paired timing; representative heterogeneous mixtures;
large-population shared-destination amortization; retained/transient peak
memory; large-world admission; platform and actual downstream journey
qualification.
The lab workloads remain advisory and the new experimental directory is
explicitly unrepresented in paired sentinels until suitable calibration exists.
Existing shared infrastructure retains its prior sentinel selection.

## 2026-09-14 - Separate merge CI from broad periodic campaigns

- **Hypothesis:** repeating the complete analysis and platform matrix after
  every merge spends runner time on overlapping evidence; retaining the PR
  baseline and unconditional main TSan should preserve prompt regression
  feedback while broader campaigns run weekly or on demand.
- **Controlled change:** main pushes select baseline quality presets. Full
  warnings, release, analysis, macOS, compiler floors and calibrated benchmark
  thresholds move to weekly/manual runs. Release identity validation remains
  independent. Advisory benchmark history stays on completed main runs;
  cancellation can still leave gaps between merged commits.
- **Method and evidence:** workflow/classifier/hook regression tests verify
  PR, push, scheduled and manual selection plus exact release identity.
  Local validation passed 382 Python checks. The pre-push CTest run passed
  with no failures across 1,645 discovered cases in 146.70 seconds (one
  platform-inapplicable case skipped). These establish correctness, not a
  controlled hosted speedup. Hosted job evidence is retained on
  [PR #312](https://github.com/kindjie/tess/pull/312).
- **Result and decision:** accept removing the duplicate broad matrix from
  each main push. PR gates, main TSan and baseline collection remain. Detection
  of macOS, floor-toolchain and full-analysis regressions may now take until
  the weekly run; dispatch those checks for affected changes before merging.
- **Deferred:** measure comparable completed main runs before claiming a
  runtime or runner-cost percentage. Reconsider cadence when a periodic job
  finds regressions missed by the retained baseline. Closing cancellation
  gaps in benchmark history is separate work; this change does not promise
  evidence for every merged SHA.

## 2026-08-28 - Characterize path-strategy crossover envelopes

- **Hypothesis:** cold route caches, shared-goal fields, and weighted batches
  repay setup at platform- and workload-specific request counts that a fixed
  100-request comparison cannot reveal.
- **Controlled change:** added an isolated `lab/` benchmark sweep that pairs
  identical worlds and request arrays across counts and validates status,
  legality, endpoints, and cost outside timing.
- **Evidence:** exact-commit runs completed all 91 primary cells and the
  bounded capacity ladders on an Apple M3 Max and Steam Deck. The public
  [`path-strategy-crossover`](evidence/v1.0/path-strategy-crossover/README.md)
  record retains the method, normalized samples, counters, environments, and
  controlled stop details. All Deck primary cells met the 5% variation limit;
  40 M3 cells did not and remain excluded from crossover calculation.
- **Result:** room-portal field construction crossed between 10 and 16
  requests on M3 and 4 and 8 on Deck. Deck exact and suffix caches crossed
  between 2 and 8, while M3 showed accepted cache wins by 4 and 8 without an
  accepted lower boundary. One-goal weighted batching crossed between 2 and 4
  on Deck and showed a qualified win by 8 on M3. Eight-goal batching first won
  materially at 10 on both; all-distinct fallback remained inconclusive.
- **Capacity result:** after the 4,096x4,096 preflight showed headroom, the
  opt-in envelope was extended through 16,384x16,384 and 131,072 requests.
  Most Deck grid ladders completed 8,192x8,192 before a controlled 16,384x16,384
  stop; most M3 ladders completed the 16,384x16,384 ceiling. Reuse-heavy
  request ladders reached 131,072 on both, so that figure is a tested floor,
  not a platform maximum.
- **Decision:** keep logically cold population/build work in the measured
  operation while pre-reserving reusable storage, and publish per-platform,
  workload-specific brackets. Keep the campaign advisory and warm replay in
  the existing cache and field-product families. Defer a
  worker-owned multithreaded throughput campaign; require a real GPU path
  provider before claiming GPU pathfinding measurements.

## 2026-08-27 - Two provisional 2x ceilings recalibrated to the file's own bootstrap convention

**Question:** `path/weighted_batch_planner_100_neargoal_open_512x512`
cancelled two default-branch runs. Is that a regression, or is the
ceiling wrong for the environment it runs in?

**Answer: the ceiling was wrong.** The benchmark's work counters are
identical across passing and failing CI runs -- `avg_expanded_nodes=20.2`,
`expanded_total=2.02k`, `cost_total=1.92k`, `field_builds=2` -- so the
algorithm did the same work each time and only elapsed time moved. That
rules out an algorithmic regression without needing a bisect.

**Evidence.** Local median 53,316 ns at 0.32% CV over ten repetitions on
Apple M3 Max, essentially the 50,096 ns the ceiling was derived from in
July. The decisive number is from the environment that failed: four
recorded `benchmark-baselines-*` artifacts from main runs put this
benchmark's *median* between 68,331 and 101,147 ns on hosted runners,
against a ceiling of 101,000 ns. A gate calibrated below the median of
its own environment fails on noise by construction and cannot be fixed
by rerunning.

**Decision: accept.** Both remaining provisional 2x entries in
`bench/thresholds/path.json` move to the 6x bootstrap over a fresh local
arm64 median that the other 89 thresholds in that file already use
(101,000 to 320,000 ns; 182,000,000 to 358,000,000 ns). This applies an
existing rule to the two entries that predated it rather than inventing
a number to clear a failure.

**Not addressed.** The same file still carries seven explicitly
uncalibrated `BOOTSTRAP 4x` entries, each recording its own retry
condition ("recalibrate at 2x the max over ten CI baselines"). Those are
labelled as provisional in the manifest and are untouched here.

**Retry conditions:** recalibrate from CI baselines rather than a local
median once ten post-change main runs have accumulated for these two
benchmarks, which is the treatment the file's other bootstrap entries
name for themselves.

## 2026-08-24 - D* Lite screen rejected at feasibility once both arms were counted with the same ruler

**Question** (pre-registered in issue #255; amendment 1 recorded
review-driven conformance corrections before the corrected run): does a
goal-keyed D* Lite that repairs search state across version-marked
edits do materially less work per edit-query cycle than fresh
`tess::astar_path`, and does the advantage survive into wall time?

**Answer: no, at stage 1.** The first capture reported a stage-1 pass
(pooled work ratio 1.913 against the >= 1.5 bar) and a wall-time
rejection -- an "inversion." Review found the pass was a counter
artifact: every incumbent neighbor candidate was counted while a D*
Lite `update_vertex` counted as one unit, hiding its per-neighbor rhs
re-scans. With symmetric accounting -- plus the registration's other
under-implemented terms fixed (true Manhattan-2 route-local offsets,
an incumbent-derived pregenerated edit trace so both arms replay one
identical workload, warm-allocation and memory gates enforced, the
sweep replayed twice with identical digests) -- the pooled median
ratio is **1.012**: the repair machinery does essentially the same
abstract work as searching fresh, and the registration's stop
condition rejects without a hardware campaign. The retained M3
wall-time capture corroborates as context: its 12 uniform-locality
cells (which the trace defects do not touch) hold 11 confirmed
material regressions, up to +1,788% relative.

**The durable lessons.** (1) Count both arms with the same ruler:
asymmetric counters manufactured a feasibility pass that two further
stages of measurement then had to un-earn. (2) The prior capture's
lesson survives in corrected form: op-count ratios predict wall time
only over comparable primitives; weight by per-op cost or measure it
directly before promising timing. (3) The consistent-pop discard
defect (a consistent vertex popped through the underconsistent branch
toggles g to infinity and back forever) is recorded for any successor.

**Consequences.** No library change existed in either arm; the record
is the disposition. P6's opening condition stays unmet (no new
open-set structure merges); P2 stays closed (cost, not semantics).

Evidence: `docs/planning/evidence/v1.0/p5-dstar/`.

## 2026-08-24 - Congestion pricing revalidated at full supported coverage; retained as a caller recipe

**Question** (pre-registered in issue #256; amendment 2 added the
plan-mandated demo-classifier judge after review caught the original
registration gating on the wrong harness; amendment 3 -- posted before
its run -- added the full supported-population matrix, exact gates,
and a pre-declared value rule after a second review round showed the
two-population sample could not close the plan's "every supported
population" gate): does one bounded dynamic price policy (per-tile
cost `1 + min(3, live agents within Manhattan 1)`, every 4 ticks,
versioned edits) preserve terminal classification and buy anything?

**Answer: retained.** Across seven scenario geometries (the native
CLI's full set, browser-incremental's progressive wall admission
included per the amendment-3 addendum) x all 64 supported populations
(448 cells): priced classification retained or
improved everywhere, zero crowd-blocked and zero durably-unreachable
in the priced arm, replay bit-identical, every scenario wall admission
assertion-checked, and the canonical tier's own 41 arrival-incomplete
tip cells (every population >= 384, stranded at the 5000-tick cap)
all complete under pricing. Pre-declared value rule: pooled gm of
priced/canonical ticks 0.4180, CI [0.3859, 0.4522] -- PASS, on both
platforms with byte-identical tables. The
boundary in exact numbers: goal-wall regresses at gm 1.49 (up to
+89%) with classification intact, and the originally-registered C0
substrate screen stays failed as the sensitivity record (17 of 132
fixpoint seeds reclassify chaotically). Outcome-level only: waits and
gate utilization were not instrumented, so no mechanism claim is made.

**Consequences.** Pricing is documented as a caller recipe with its
boundary in the spatial-coordination architecture notes; no library
change, demo spread default unchanged. C6 dispositions without a run:
no MECHANISM-level capacity premise was isolated for a crossing
reservation to represent (the earlier "served premise" phrasing
overclaimed and is corrected). The review sequence itself is part of
the record: two rounds each invalidated a verdict-carrying element
(wrong judge; insufficient coverage), and both corrections were
registered before their reruns.

Evidence: `docs/planning/evidence/v1.0/c5-congestion/`.

## 2026-08-23 - Resumable A\* screen: semantics proven, rejected on scheduling value

**Hypothesis** (pre-registered in issue #240, revision 2 plus a
scope-and-accounting amendment posted before data): a single A\* query can
pause and resume across ticks with caller-owned state without changing its
route, and bounding per-tick search work has scheduling value, defined as
worst-case per-slice heap work actually bounded AND total non-expansion work
growing at most 10% under an accounting where the resumed arm pays every
capture probe and revalidation check the mechanism performs.

**Prototype.** Slice state carried on `PathScratch` behind
`-DTESS_P2_RESUMABLE` (never merged; recorded in the evidence directory).
Single implementation, loop-top slice boundary before any frontier
operation; the dense fast-path preamble is an atomic slice 0; dependency
capture at chunk granularity `(chunk_key, content_version,
residency_generation)` on first read -- preamble reads via a scoped hook on
the passability leaves, heap-loop reads via a bounds-guarded face walk --
revalidated at every resume before any scratch access. Scope: the
orthogonal unit core, dense and sparse; the weighted fallthrough ignores
the slice detectably.

**Semantic gates: all passed.** Byte-identical routes and exact expansion
equality over every slice schedule (44/44 runs, every run verified to have
actually paused -- an earlier probe revision never checked engagement and
could have reported vacuous identity over preamble-answered runs).
Cancellation with state-object reuse; misuse (different request on resume)
aborts under asserts and is refused with recovery in release. Staleness:
version-marked edits of captured chunks detected; edits of
verified-uncaptured chunks do not false-positive; raw unmarked writes
demonstrated undetectable, pinning the declared scope. Sparse residency:
eviction, slot aliasing, same-key rematerialization (content version
restarts at zero; the generation decides), and absent-becomes-resident all
refuse at the resume boundary before any aliased scratch read. Paused
state adds 312 B + 152 B against a 4096-node incumbent scratch; no warm
allocation.

**Scheduling value: rejected.** The per-slice expansion bound holds
everywhere, but the cost bar fails in every configuration: best case
+28.4% (k=64, 64x64 serpentine) against the 10% ceiling, +50.2% at
256x256, and fine slicing is pathological (k=1 at 256x256 pays 19.4x the
baseline's total non-expansion work). The dominant term is per-resume
revalidation, whose size is the captured dependency set; that set grows
with map extent (13 -> 43 -> 151 chunks across two doublings) because the
fast-path preamble genuinely reads along full axis extents before falling
through. The rejection is robust to accounting: charging revalidation
alone still fails at k <= 8 everywhere and at every k on 256x256.

**Decision: reject.** The prototype is removed from the branch; the
evidence directory `docs/planning/evidence/v1.0/p2-resumable/` retains the
recorded prototype diff, the three measurement programs as source, and
their captured outputs. No timing was read, so no two-platform campaign
was required. Reconsideration condition (pre-registered): acceptance of a
future incremental-replanning candidate reopens the question with a
different continuation shape, and can reuse the proven staleness and
residency-revalidation design; the dependency-capture cost structure is
what must change.

## 2026-08-23 - Reciprocal conflicts: production tier fails three fixtures; C4 opens

**Question** (pre-registered in issue #247 plus one amendment recorded
before the evidence): do the current movement tiers resolve canonical
reciprocal conflicts within a pre-registered bound -- arrival at the
no-progress fixpoint AND ticks <= max(3 x optimal, optimal + 8), optimal
from an exhaustive joint-space BFS oracle -- or does PR C4
(conflict-local temporal escalation) open on a proven failing fixture?

**Answer: C4 opens.** The production PIBT tier
(`tick_weighted_path_agents_with_pibt` under `RouteAttachmentRanking`,
the C0-pinned configuration) fails three of six hand-built fixtures,
deterministically: the mid-corridor pocket-yield corridor (both agents
wedge), the four-agent junction cross (all four wedge), and the
queued-yields corridor. Where it passes, it is exactly optimal (Permit
head-on swap in 5 ticks; the 2x2 rotation cycle in 1 tick under both
swap policies).

**The failure is myopia, not ranking.** A diagnostic arm ran the same
machinery under per-agent exact BFS ranking -- the configuration the
pinned pocket-yield regression proves can yield when the yielder is
cornered adjacent to the pocket -- and it fails the same three fixtures
identically. A mid-corridor pocket is enterable from exactly one tile;
the retreating yielder passes it while retreat and pocket rank equally,
and beyond that tile no single-step decision recovers. One step of
foresight separates the pinned regression's pass from these failures.

**The queued-yields self-seal is the sharpest exhibit.** The tier's
partial success creates the unsolvable instance: one opposing pair
arrives and settles, and the settled tiles wall the one-wide corridor,
structurally sealing the other pair's goals on terrain that is fully
open (`structural_seals = 0`). Order-of-arrival is the difference
between the oracle's full 15-tick resolution and a permanent seal, which
gives C4 a concrete case beyond any bounded look-at-the-live-conflict
horizon -- the plan's WHCA-failure-mode clause made concrete.

**Everything merged.** Fixtures, oracle (anchored on hand-computed
cases: rotation 1; Permit head-on 5, since parity makes 4 impossible;
Forbid bare corridor unsolvable), digest table with `SwapPolicy` mixed
in, and verdicts pinned at observed values -- three of them failures
that C4 must flip. Context arms recorded: the joint movement tick
passes swaps and rotations and fails the three foresight fixtures; the
sequential mover fails everything, as the library documents (no swap or
cycle capability). Every arm replays bit-identically. Tick counts
decide; no timing, so no two-platform campaign.

Evidence: `docs/planning/evidence/v1.0/c3-reciprocal/`; regression
suite: `tests/tess_reciprocal_conflict_test.cc`.

## 2026-08-23 - Gated JPS: -81% to -90% on structured maps, rejected on a +109% rubble regression

**Hypothesis** (pre-registered in issue #249): a 4-connected Jump Point
Search specialization behind a strict compile-time capability gate
(dense, orthogonal, DefaultSteps, unit cost, 2D, no provider) materially
speeds up eligible exhaustive searches on at least one platform without
materially regressing any family x size on either.

**Prototype.** Behind `-DTESS_P3_JPS` with a caller opt-in flag on
`PathScratch`, retaining the incumbent's entire pre-search fast path and
replacing only the exhaustive heap loop. Horizontal-primary canonical
scans: vertical scans stop only at the goal tile or forced neighbors;
horizontal scans also stop where a vertical probe finds something (the
4-connected analogue of 8-connected JPS's diagonal-ray probes); closed
per (tile, incoming direction), reopened on strict g improvement. Three
correctness lessons the oracle caught, recorded for any future
4-connected attempt: symmetric two-axis pruning is incomplete (rubble
costs above optimal); goal-ROW stops in vertical scans make every column
probe-positive and collapse the search to per-tile expansion; and
without the per-direction closed mask, equal-g jump-point cycles
re-expand forever.

**Correctness: all gates passed before timing.** 160 pre-registered
trials across open/wall-gap/maze/rubble at 64x64 and 256x256: cost
equality with an independent BFS oracle and the incumbent on every Found
trial, oracle-checked route validity, Found/NoPath agreement including
disconnected pairs, bit-identical determinism, and byte-identical
flag-ignored behavior for 3D and sparse worlds (hex, weighted, and
provider models cannot reach the branch by construction).

**Performance: rejected as pre-registered.** M3, paired interleaved A/B
with A/A calibration (clean), 10 reps, 8%/2000 ns materiality floors:
wall-gap -88.5%/-90.2%, maze -85.2%/-81.0%, rubble_64 -27.0%, open
immaterial (the shared preamble serves it) -- and **rubble_256 +109.4%,
CI [+107.9%, +111.2%], confirmed on the tool's rerun**. The accept bar
required no material regression on either platform, so the confirmed M3
regression settles the verdict and the Steam Deck leg was not run: it
could only add regressions, never remove this one. Counters substantiate
the mechanism: the JPS arm halves heap work on rubble_256 (32.9k vs
60.8k pushes) but pays 11.2x the passability reads (176.4k vs 15.7k) --
at 25% obstacle density jump segments are short and every horizontal
step pays two vertical probes, the known weakness of scan-based JPS on
high-density maps.

**Decision: reject; prototype removed from the branch.** Evidence
(prototype diff, programs as source, both paired-bench JSONs, counters,
correctness capture) in `docs/planning/evidence/v1.0/p3-jps/`.
Reconsideration: a block-based bitboard-scanning variant addresses
exactly the read amplification that decided this screen and would be a
new experiment; the recorded -81% to -90% structured-map ceiling is what
it stands to capture. A future 8-connected (DiagonalSteps) movement
addition also reopens the question with the classic algorithm.

## 2026-08-23 - Fungible goals: rejected; the value is dispatch quality, not reassignment

**Hypothesis** (pre-registered in issue #241, revision 2 plus amendment 1
recorded between the fixture merge and any arm code): with an anonymous
goal pool of M >= N interchangeable goals, reassigning targets during
movement beats the best assignment a caller can make at dispatch, without
changing terminal outcomes or breaking accounting. Acceptance bar: paired
geometric mean of ticks-to-fixpoint against the OPTIMAL one-shot dispatch,
at least 8% in the candidate's favour with the bootstrap CI excluding 1.0.

**Design.** The pool fixture merged first (#245) as its own arm-neutral
commit: agents placed goal-less, 21-entry digest table, M = N pool equal
to the paired C0 instance's goal sequence, larger pools prefix-coherent.
Three arms in one binary on identical instances: greedy dispatch, optimal
dispatch (exact rectangular assignment), and the candidate -- optimal
dispatch plus the amendment's policy (single best strictly-improving move
per tick over unheld-goal moves and pairwise exchanges, improvement > 1
tile, applied only through `set_path_agent_goal`). One shared distance
(BFS on bare terrain) for dispatch, reassignment, and the contention
metric. 7 families x 3 pool sizes x pre-registered trials = 396
seed-cells; every arm replayed per seed with bit-identical outcomes
required.

**Result: reject.** Pooled gm(C/B) = 0.9797, CI [0.9580, 0.9986] over 382
included seeds -- a real but 2% improvement against an 8% bar. At M = N
the candidate shows no benefit and trends harmful (gm 1.0154, CI
[0.9960, 1.0457], includes 1.0); the ring cell (gm 1.0924) shows the
mechanism: with no goal surplus the policy can only exchange, and
exchange churn slows settling. The
per-surplus cells (M = 1.25N: 0.9577, M = 2N: 0.9684) are the candidate's
best and still miss the bar. The rejection is not a vacuous null: Control
B still saw an improvable matching on 11.8% of ticks pooled, headroom the
policy could not convert into settling speed. Residual (non-arrived)
counts never favoured the candidate in any cell, and colony M = N
exceeded the 20% exclusion cap, falling to residual counts that also
favour Control B; dropping the
uninterpretable cell's surviving seeds moves the pooled statistic only
from 0.9797 to 0.9789.

**The retained finding is the pre-named alternative.** Greedy dispatch is
47% slower than optimal dispatch on the same pools (gm(A/B) = 1.4739, CI
[1.4103, 1.5411], over the 278 of 396 seeds surviving the same severity
rule): the anonymous-pool advantage overwhelmingly lives in
the one-shot matching made at dispatch, which is fully expressible today
through `set_path_agent_goal` with no library change. The caller recipe:
solve the assignment well once (optimal is cheap at 48 x 96), and do not
bother reassigning mid-movement on distance grounds -- with no surplus it
showed no benefit and trended harmful.

**Gates all passed**: `GoalOccupied` zero in every arm (its reclassification
as a defect gate held), flow admission and retention identities at
quiescence, `superseded` exactly equal to reassignment calls so no
invisible goal mutation, `completed` equal to arrivals, per-tick
assignment validity, bit-identical replay of every arm on every seed.

**Decision: reject; no arm code merges.** Evidence (program source and
captured output) in `docs/planning/evidence/v1.0/c2-fungible/`.
Reconsideration: an in-tier mechanism using congestion-aware costs where
the caller layer cannot reach would be a new experiment; a distance-based
caller-layer policy is answered here.

## 2026-08-23 - Conflict-local escalation: resolves all three C3 conflicts; global arming declined

**Question** (pre-registered in issue #253 with two recorded
amendments): can a conflict-local, completion-planning escalation --
detection, bounded component extraction, an exact joint-space solver,
ordered execution -- flip C3's three pinned production-tier failures
within C3's own bound while preserving canonical behavior elsewhere?

**The mechanism** (Phase A, harness-level, behind no public API):
trigger on K = 8 no-progress ticks OR an imminent seal (an arrival
whose settle would strand a live agent -- discovered necessary because
queued_yields' seal forms at tick ~7 and terminal-set monotonicity
makes repair impossible, only prevention); component closure with
region radius 2 growing once to 4 on unsolvable; A_max 6, T_max 32,
solver cap 250k states (amendment 2, reduced from 2M, verified
outcome-identical), over-bounds = counted skip, never truncation;
whole-plan invalidation; deterministic throughout.

**Fixture gates: all pass.** pocket_yield 24 ticks (bound 24, 1 fire),
junction_cross 20 (bound 27, 1 fire, 3,024 solver states),
queued_yields 22 (bound 45, 2 fires, zero seals, all four arrive --
the C3 self-seal exhibit resolved by ordering). The three C3 passes
are untouched: zero fires, tick-identical, digest-identical.

**Substrate gate: failed, and the failure is the finding.** Across the
132 C0 seeds: all 71 clean seeds strictly inert (zero fires,
digest-identical); 61 residual seeds -> 56 identical, 3 strictly
better (three sealed agents converted to arrived), 1 mixed, 1 worse;
aggregate +3 arrived, -2 wedged, -1 sealed. But per-agent severity
non-worsening fails on 2 seeds: a locally sound, oracle-exact
intervention still perturbs the global trajectory, and the divergence
can strand an agent far from any fired component. Per the
pre-registration's stop condition the gate was applied, failed, and
NOT amended a second time.

**Disposition: attempted-with-partial-success; Phase B not proposed.**
The mechanism, fixtures, and pinned substrate measurement merge as
test support; the production tier is unchanged and C3's pins still
describe it; no planning authority is granted. Three fixed mechanism
defects are recorded for any successor (settled-agents-in-region plan
invalidation, aborted-tick starvation, trigger cooldowns), plus the
open problem that decides promotion: bounding trajectory divergence --
an intervention protocol whose global effect is provably no worse per
agent, or an accepted quality-delta contract in place of Pareto
safety. Detector cost (per-tick reachability probes) is a second
promotion blocker, needing incremental reachability.

## 2026-08-23 - Bidirectional A*: rejected; both frontiers fail a misleading heuristic symmetrically

**Hypothesis** (pre-registered in issue #251, reusing P3's domain gate,
families, correctness gates, and decision rule verbatim): a whole-query
bidirectional unit search over the P3-eligible domain materially speeds
up at least one family x size on one platform without materially
regressing any on either.

**Prototype.** Behind `-DTESS_P4_BIDIR`, caller opt-in on `PathScratch`,
incumbent fast paths retained, only the exhaustive loop replaced. Two
Manhattan-guided frontiers alternating by open-list size; best meeting
cost mu; termination mu <= max(minf_forward, minf_backward), validated
empirically by the oracle on all 160 trials. The backward direction
carries one additional node-array set on the scratch -- the
pre-registered memory bound, met by construction.

**Correctness: all gates passed** -- cost equality with oracle and
incumbent, route validity, NoPath agreement, determinism, and
byte-identical flag-ignored behavior for hex, weighted,
provider-composed, sparse, and 3D callers (instantiated, per the gate
tightened in P3's deviation note).

**Performance: rejected -- five confirmed material regressions on M3.**
wall_gap +55.0%/+259.9%, maze +13.3%/+70.0%, rubble_256 +265.3%; the
sole win rubble_64 -15.8%; open cells immaterial (shared preamble). A/A
clean. Counters on the timed wall-gap workload: the bidirectional arm
did MORE work, not less -- 1.40x pushes (1.35M vs 0.97M), 1.31x pops,
1.38x touched nodes, equal reconstruct totals -- because a serpentine
misleads the backward Manhattan heuristic exactly as much as the
forward one, both directions flood, and the safe termination bound
keeps both floods alive nearly to completion, all paid at binary-heap
prices against the incumbent's near-free two-bucket dial. The Deck leg was unnecessary: the no-regression rule is
platform-existential and M3's regressions are confirmed
(pre-registered as the P3 precedent this time).

**Decision: reject; prototype removed from the branch.** Evidence in
`docs/planning/evidence/v1.0/p4-bidir/` (prototype diff including the
branch-only bench source -- the recording gap P3's addendum documents
is closed here by tracking the bench via intent-to-add). Whole-query
bidirectional search has no niche against this incumbent in this
domain: where the heuristic works the incumbent is near-minimal; where
it fails, it fails both directions symmetrically. Reconsideration: a
weak-heuristic or heuristic-free search surface would reopen the
question; P5's D* Lite screen does not.

## 2026-08-22 - Portal seam index screened and rejected on measured ceiling

- **Area:** chunk-seam portal selection (`tess::detail::best_chunk_portal`)
  after PR #213's selection-scoped portal memo.
- **Hypothesis:** the memo answered repeated calls within one selection
  (66.7-67.1% of calls), so the residual per-call seam walk still holds a
  material, removable share of the end-to-end portal tick, and a private
  seam-local index could remove it. Pre-registered as issue #234 before any
  measurement, with one amendment recorded before any A/B number existed.
- **Method:** the screen measures the ceiling instead of estimating it. An
  earlier draft proposed deriving the removable share from profile
  attribution; that was withdrawn as undecidable, because the seam walk is a
  fully inlined lambda in a header template at `-O3`, so per-line self time
  inside it is not credible and Zen 2 cycle sampling skids without IBS. Worse,
  it would have left "which instructions count as scan" to be settled after
  the numbers arrived.

  In its place, a **seam-keyed static stand-in**: at first query per ordered
  chunk pair, precompute the passable seam targets in the authoritative scan
  order into a flat table, then score only those. The stand-in performs no
  invalidation, no validity check, and no memory discipline, so it bounds a
  real index's **obligations**. It does not bound representation: it holds
  each entry in its own heap-allocated target list, and a flat-arena or packed
  layout could do less per-call work on the hot path. Both screened cells hold
  topology static, so an index would pay its invalidation obligation zero
  times there — meaning a better-engineered index could beat this stand-in on
  exactly these workloads. What is measured is the ceiling of *this
  representation*, not of every possible index. It is keyed on the seam and
  never on `(current, goal)`; a goal-keyed cache would measure cross-selection
  memoization, a different candidate. The measurement scaffolding is retained
  as evidence.
- **Identity:** both arms build from one worktree at merged `main`
  `11cf6428`, differing only by `-DTESS_P1_SEAM_STANDIN`. Before timing,
  counter identity was verified at fixed iteration counts on both devices:
  every portal, tick, and segment counter matched exactly, so the measured
  delta is attributable to seam work and not to changed downstream work.
- **Environment:** M3 under the `bench` Release configuration; Steam Deck
  (Zen 2, SteamOS 3.x, all eight CPUs at the `performance` governor) with a
  steamrt4 clang Release build. Paired interleaved A/B through the
  repository's own `tools/paired_bench.py` at its declared parameters — ten
  repetitions, 8% relative effect floor, 2000 ns materiality floor, 2000
  bootstrap resamples, 95% confidence. Absolute times are never compared
  between devices.
- **Calibration:** A/A passes were clean on both hosts. M3 paired deltas ran
  0.2-1.0%; Steam Deck ran 0.0-0.5%. Twice the A/A p95 therefore sits well
  under the 8% relative floor, so the floor binds rather than measured noise.
  On the primary cell the 2000 ns absolute floor is the larger constraint —
  about 12.8% on M3 and 9.6% on the Deck.

  The pre-registration's amendment described adopting the tool's declared
  parameters as "stricter, not looser". That was one-sided and is corrected
  here: raising the absolute floor from the maintenance campaign's 500 ns to
  the tool's 2000 ns tightened the **go** bar while loosening the
  material-**regression** criterion on the Deck primary cell, from an
  effective 8% to 9.6%. The outcome is unaffected — the observed 10.8%
  regression clears both — but the direction should be recorded both ways.
- **Result, primary cell**
  (`path/agent_tick_100_weighted_goal_churn_portal_512x512`): M3 improved
  18.4% (95% CI 16.2-19.2% faster); the Steam Deck **regressed 10.8%**
  (95% CI 10.2-11.6% slower).
- **Result, secondary cell**
  (`path/agent_tick_100_weighted_fresh_churn_portal_512x512`): M3 improved
  4.1%; the Deck regressed 1.1%. Neither is material.
- **Result, guardrails:** every edit and dirty cell was immaterial on both
  devices, but "immaterial" is not "inside noise": two Steam Deck intervals
  exclude zero — `unit_dirty_world_edit` at +0.5% (CI +0.19% to +0.57%) and
  `weighted_shared_dirty`'s confirmation at +0.4% (CI +0.06% to +0.55%). Both
  sit far under any material threshold and change no conclusion.

  The guardrail reading is weak for a second and more important reason. The
  stand-in's table is `thread_local`, lives for the process, and is guarded
  only by comparing the world's address. `paired_bench` runs all five cells in
  one process per round, and `weighted_shared_dirty` shares the
  `WeightedPathWorld` instantiation — and therefore that table — with both
  portal cells, over stack-allocated worlds whose addresses can repeat. That
  cell also edits the world, and the stand-in never invalidates, so its head
  arm may not be computing the same portals at all. The two decision cells are
  insulated: they use a byte-identical map, and the `unit_dirty` cells use a
  separate `PathWorld` instantiation with its own table. Nothing here can move
  the decision, but the dirty-cell guardrails are not evidence that a real
  index would be free on edit-heavy work. That cost remains unmeasured.
- **Decision: reject; the index is not implemented.** The governing ground is
  the pre-registered go bar, which reads the stand-in's own decision
  statistic. That statistic, declared in advance as the geometric mean of the
  two portal cells, was 11.5% on the M3 against a 16% bar. It fails on the
  interval as well as the point estimate: composing the interval-optimistic
  ends still yields only 12.4%. Any stricter composition of the amendment's
  per-cell floors than the 8% device floor used here would raise the bar above
  16%, so the result fails under every reading. The Steam Deck's own decision
  statistic is a 5.8% regression, so the "other device at least at its own
  threshold" prong fails independently.

  The cross-hardware rule corroborates, with a narrower claim than it first
  appears to carry. The Deck's confirmed 10.8% regression on the primary cell
  shows that *this representation* regresses on Zen 2, not that any index
  must. The go bar does not depend on that distinction.

  The remaining headroom makes a better representation an unpromising bet
  rather than an untried one: the secondary cell improved only 4.1% while
  paying no index obligations at all, so closing a 4.5-point geomean gap would
  have to come from layout alone.

  On the tool's labels and thresholds: `paired_bench` gates on
  `ci_low > 8%` **and** a median paired delta above 2000 ns, so the two floors
  bind different statistics rather than combining into one percentage. The
  9.6% figure quoted above is the absolute floor expressed against the Deck
  cell's base time, useful for comparison but not a check the tool performs.
  Separately, the M3 artifact labels the primary cell `immaterial-scale`
  despite its 18.4% improvement: that label means an *unflagged* result at
  this base time is not a statistical refutation, not that the observed effect
  is immaterial. The Deck's cell at the same scale flagged and confirmed.
- **What the split means.** The same change is a large win on Apple Silicon
  and a material loss on Zen 2. The stand-in trades a tight sequential scan
  over packed page data for indirect iteration over a heap-allocated target
  list. Fewer tiles are examined, but the survivors are reached through a
  pointer with a larger per-entry footprint. That trade appears to pay on the
  M3 and not on the Deck. This is a hypothesis about the mechanism, not a
  measured attribution; the screen decided on the end-to-end result and did
  not profile the split.
- **Limitations:** the measured object is one representation — a table of
  passable seam targets iterated in scan order. A packed-bitset representation
  is a different candidate with a different memory profile, and this result
  does not decide it. Note, though, that a bitset variant still visits every
  seam tile position and would save only the page loads, which is the part the
  Deck appears to prefer as it stands. Both workloads hold topology static, so
  nothing here measures invalidation cost.
- **Reconsideration condition:** a change that materially raises seam-scan
  width — larger chunks, a denser passability predicate, or a movement class
  with expensive passability — re-opens the ceiling measurement. A change that
  only lowers call count does not, because the memo already owns call count. A
  materially different index representation may be screened separately, but
  must clear the same two-device bar.
- **Evidence:** `docs/planning/evidence/v1.0/p1-portal-seam/` retains the
  calibration and ceiling artifacts for both devices and the measured
  scaffolding, alongside a README recording the exact invocations, the device
  and binary identities, and the counter-identity dumps. The rejected code is
  removed from the branch; the recorded scaffolding is the retained artifact.

## 2026-08-22 - PIBT hindrance tie-break rejected on classification regression

- **Area:** the PIBT movement tier's resolution of candidates that tie on the
  route-attachment rank, currently decided by enumeration order.
- **Hypothesis:** choosing among equal-rank candidates by a hindrance measure
  improves movement quality on dense fixtures without regressing terminal
  outcomes, determinism, or tick cost. Pre-registered as issue #238 with one
  amendment recorded before implementation.
- **Definition, rewritten before implementing.** The first definition —
  "agents for which this tile is currently their best-ranked candidate" — was
  withdrawn as incoherent with the algorithm. PIBT computes ranks lazily, per
  agent, only when that agent begins deciding, and discards the frame after.
  Under the reading "ranks retained from earlier deciders" no such store
  exists, so the highest-priority decider always sees hindrance zero; under
  the reading "decided agents' chosen tiles", every decided destination is
  already claimed and vertex-rejected before a tie-break could see it. Both
  readings degenerate. The replacement counts other active agents whose
  retained route's next point is the candidate tile, which is fixed before any
  decision in the pass, independent of decision order, and adds no
  ranking-oracle calls.
- **Implementation:** no library change. The tie-break composes into the
  ranking oracle as `rank * 8 + min(hindrance, 7)`, which makes attachment the
  primary key, hindrance the secondary, and enumeration order the tertiary —
  the tier already breaks rank ties by enumeration order. Both arms are two
  oracle objects in one binary. The composition is piecewise because
  `RouteAttachmentRanking` returns disjoint attached and detached ranges and
  scaling the detached range would overflow; a test pins that the scaled
  attached maximum stays below the detached base for the committed shape.
- **A design flaw the tests caught.** The first draft rebuilt the hindrance
  index before each tick. Routes do not exist until the tier's planning pass
  runs, and planning happens inside the same call as movement, so that index
  was a pass stale and empty outright on the first tick. The rebuild moved to
  first use within a pass, which places it after planning and before any
  decision. It stays order-independent because the index is a pure function of
  the agent array and retained routes, neither of which a ranking call
  changes.
- **Method:** C0's committed fixtures and seed schedule — 132 seeds across
  seven families — run paired, arm against arm, on identical instances. Both
  arms replay bit-identically per seed, which is a gate rather than a result.
- **Result, classification:** on the colony family the candidate produced **22
  agent-level regressions against 13 improvements**, and sealed counts rose
  from 294 to 302. Every other family was byte-identical in classification.
- **Result, exclusion:** colony excluded **12 of 20 seeds** (60%) for
  classification change, far above the pre-registered 20% cap, so colony's
  tick metric is uninterpretable by the rule declared in advance and the
  decision there falls to residual counts — which regress.
- **Result, ticks:** pooled paired geometric mean over the 120 comparable
  seeds was 0.9948, a 0.52% improvement against an 8% material bar. On the two
  families with any tick headroom the effect is absent: warehouse was
  identical to the tick (2,246 against 2,246) and ring improved 0.11%.
- **Decision: reject.** The pre-registered stop condition fires on the first
  criterion — any seed regressing its terminal classification is a rejection —
  so the tick metric never needed to decide. It agrees anyway.
- **The null is not vacuous, but the first check offered for that was the
  wrong measurement.** A tie-break that never fires would produce the same
  flat result while testing nothing, so the claim needs evidence. Counting
  ranking calls with a nonzero hindrance term — 2.4% to 14.9% depending on
  family — does not supply it: the composition preserves every strict base
  ordering, so hindrance can only matter where two candidates in one decision
  frame tie on base rank and differ in hindrance. A nonzero term on a
  candidate that was never tied proves nothing.

  What does establish it is outcome divergence. Six of seven families produced
  different results under the two arms: ring 3,351 against 3,343 ticks,
  random_sparse 1,858 against 1,857, random_medium 1,854 against 1,855,
  random_dense 2,182 against 2,186, adversarial 372 against 369, and colony
  diverging on 12 of 20 seeds. The mechanism demonstrably fires and changes
  decisions; it simply does not improve them.

  Warehouse is the exception and is recorded as **inconclusive on engagement**
  rather than as the clearest case. Its two arms are identical — 2,246 ticks
  against 2,246, no classification change — so nothing distinguishes "the
  tie-break fired and did not matter" from "it never fired there".
- **Stopped early, not silently dropped.** The pre-registration also declared
  a 95% bootstrap interval over the seed set, swap and backtrack-depth
  secondaries, and an allocation gate. None was collected: the arm was
  rejected on the first stop condition, and the plan permits a correctness
  failure to stop an experiment before its remaining measurements. The
  backtrack-depth counter was never built. The allocation gate is unevidenced
  rather than passed — plausible, since no library code changed and the index
  reuses its capacity warm, but it was not measured.
- **Limitations:** the fixtures are one 64x64 shape and the tier is PIBT with
  `RouteAttachmentRanking`; a different oracle would tie differently and could
  give hindrance more to discriminate. No timing was measured, because the
  arm was rejected on correctness before tick cost could contribute, and the
  cross-hardware rule was therefore never reached. Colony's result is
  dominated by seals rather than live blocking, which this mechanism does not
  address, so colony was always a weak test of the hypothesis.
- **Reconsideration condition:** a ranking oracle whose ties are both frequent
  and load-bearing among top candidates, or a fixture family whose congestion
  is live blocking rather than sealing. A larger fixture shape would also
  require rechecking the piecewise composition before reuse.

## 2026-08-20 - External maintenance adapter promotion campaign

- **Hypothesis:** the registered dirty-bit backend will materially beat the
  queued-coalescing primary control on at least one of Apple M3 and Steam Deck
  without a material primary or immediate-execution guardrail regression on
  either device.
- **Candidate and method:** source
  `b4a882bbdaa32a704109d5bdd773a1adfe45b492`, built separately with the
  recorded native Apple toolchain and pinned Steam Runtime image. Each device
  ran a separate 30-block queued-coalescing A/A calibration, then 30 paired,
  SHA-ranked blocks across dense, sparse, mixed, flush, budgeted, and
  16/64/256/1,024/4,096 registered-task cells. Every cell compared dirty bit
  with immediate, FIFO, and queued-coalescing backends. CPU time was the
  decision metric; absolute times were never compared across devices.
- **Correctness gate:** the exact source completed the normal suite with no
  failures (1,567 passed and one intentionally unsupported capability
  skipped). Adapter-focused ASan/UBSan, TSan, and warnings-as-errors runs each
  passed 21/21 cases, and campaign-tool tests passed 43/43. The adapter cases
  cover deterministic 1,000-run flush, archive-v2 and independent-rescan
  equivalence, dirty ownership, typed content/residency generations,
  generation-safe clear, retry, budget, exceptions, shutdown, concurrency,
  and warmed dense/sparse zero-allocation behavior across all backends.
- **Calibration:** every A/A workload was valid. The largest paired relative
  noise p95 was 2.21% on Steam Deck, below the frozen 10% invalidation ceiling.
  Candidate thresholds remained the predeclared maximum of the fixed floors
  and twice each device's measured A/A noise.
- **M3 result:** `flat` overall. It provides neither the material primary win
  required to graduate dirty bit nor a material regression.
- **Steam Deck result:** the aggregate primary comparison against queued
  coalescing is `flat` at +1.46%, with a 95% interval of +1.36% to +1.64%
  against the 8% relative and 4.98 us absolute thresholds. The overall device
  decision is nevertheless `material_regression`: dirty bit is materially
  slower than immediate execution in budgeted (+10.06%), flush (+10.16%),
  scaling-256 (+10.32%), and scaling-1,024 (+10.85%) cells. The scaling-4,096
  immediate interval crosses the regression boundary and is `inconclusive`.
- **Memory limitation:** isolated scaling-4,096 M3 processes recorded one-off
  roughly 1.3 MiB peak-RSS excursions under dirty bit, FIFO, and immediate.
  Exact work counters, non-monotonic repetitions, lower dirty-bit median than
  coalescing, and green sanitizer/allocation gates do not indicate a leak.
  The protocol declared no memory threshold, so this remains descriptive and
  no post-result gate was invented.
- **Decision:** `keep_experimental`. `DirtyBitScheduler` does not satisfy the
  portable performance rule. This performance-only result does not block the
  separately validated stable task, handle, result, adapter, and immediate-
  execution contract from promotion.
- **Evidence and limitation:** the public sanitized bundle is retained under
  [`evidence/v0.13/maintenance/`](../evidence/v0.13/maintenance/), separately
  manifested by its inner `PUBLIC_EVIDENCE_SHA256SUMS`; the raw set stays
  external and unchanged under
  `CROSS_DEVICE_EVIDENCE_V4_SHA256SUMS`, SHA-256
  `407f6279aad3a27442ca4fb8673712baf1b7c4a152c20e74607ff0a10cd77cb0`, with
  the sanitized and omitted members pinned in the directory's redaction map.
  The Deck wrapper's aggregate console transcript/status was not separately
  captured; authoritative calibration and candidate phase statuses,
  inventories, logs, governor evidence, and replay outputs are retained.
- **Reconsideration:** retry only after a relevant implementation, adapter,
  benchmark, fixture, compiler, flag, or SDK change, then refreeze and rerun
  correctness plus both hardware legs. A mechanical move needs an explicit
  representativeness record rather than an assumed carry-forward.
