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

Entries from 2026-08-20 through 2026-08-28 are in
[`optimization-log-archive-2026-08-28.md`](optimization-log-archive-2026-08-28.md);
entries from 2026-08-18 through 2026-08-19 are in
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

## 2026-12-27 - Merge rebuilt portals into a region graph

Accepted. After an edit, `update_region_graph` removed the portals of the
rebuilt chunks, appended the new ones and stable-sorted the whole list. About
two thirds of a single-chunk update went to that sort. The retained portals
keep their order and the new ones are appended by ascending chunk, so both
parts are already sorted and `std::inplace_merge` gives the same order. This
relies on every new portal starting in the chunk being rebuilt; provider
edges that do not are already dropped.

`topology/region_graph_update_single_chunk_512x512` went from 6.89 to 3.53
million instructions and from 2.68 to 1.03 million cycles per update,
measured as in the archive CRC entry of the same date. `std::inplace_merge`
may allocate a temporary buffer, as `std::stable_sort` did.

Existing tests compare updated graphs with freshly built ones, including
providers that emit edges for chunks they do not own.

## 2026-12-27 - Local coordination claims use the congestion table

Accepted. `resolve_local_moves` kept granted destinations in a sorted vector
and inserted each new one in place, so its cost grew with the square of the
request count. The sorted congestion table already holds one entry for every
feasible destination, and a destination can be granted only once. Its
`reserved` count therefore also answers whether the tile is claimed.

| Benchmark | Instructions before | After | Cycles before | After |
| --- | ---: | ---: | ---: | ---: |
| `spatial/local_coordination_1000x4` | 4.26 M | 2.51 M | 1.30 M | 0.94 M |
| `spatial/local_coordination_4000x4` | 35.47 M | 11.02 M | 10.52 M | 5.07 M |

Measured as in the archive CRC entry of the same date. Filtering duplicate
options is still quadratic in the options of one request. A randomized test
compares decisions, demand and reservations with an exhaustive scan.

## 2026-12-27 - Face steps reuse the origin's chunk

Accepted. In the colony, congestion and tower demos nearly all the time was
in weighted A\*, and 55–70% of that was the transition model. Each of the six
face neighbors was resolved from its coordinate, although most lie in the
same chunk as the origin.

For orthogonal lattices with default steps, the model now resolves the origin
once. A neighbor inside the chunk takes the origin's page and adds one axis
stride to its local ID and tile key. Only a step across a chunk boundary
resolves a coordinate and looks up a page. Neighbor order, probes,
node counts and the calls into a movement class are the same as before.

Ratios are after divided by before, measured as in the archive CRC entry of
the same date.

| Benchmark | Instructions | Cycles |
| --- | ---: | ---: |
| `path/astar_room_portals_512x512` | 0.800 | 0.744 |
| `path/weighted_field_product_build_8_goal_open_512x512` | 0.805 | 0.835 |
| `path/resolved_stair_provider_open_128x128x2` | 0.864 | 0.889 |
| `path/weighted_astar_batch_100_mixed_512x512` | 0.899 | 0.938 |
| `path/weighted_astar_room_portals_512x512` | 0.903 | 0.940 |
| `path/weighted_astar_sparse_blockers_512x512` | 0.894 | 0.942 |
| `path/weighted_field_product_replay_open_512x512` | 0.933 | 1.002 |

One headless run of each demo, whole process, with all four changes of this
date applied, went from 4,719 to 3,575 million cycles for the colony, 679 to
604 for the tower and 105 to 103 for the traffic demo, which spends its time
elsewhere.

Two variants were rejected:

- Leaving the inlining decision to the compiler. Clang outlined the emit
  helper together with the caller's callback, and weighted field-product
  replay retired 61–64% more instructions and took twice as long. Splitting
  the helper into separate same-chunk and cross-chunk calls did the same.
  The helper is therefore forced inline.
- Testing for an already closed tile before reading its fields in weighted
  A\*. It retired fewer instructions but took 14% more cycles on the
  congestion maze, where that branch is poorly predicted.

The tests compare every probe of every tile, forward and reverse, with a
direct reading of the world for five chunk layouts and a partly resident
sparse world.

## 2026-12-27 - Sliced CRC-32 for world archives

Accepted. A sampling profile of the dense save and load benchmarks put more
than 95% of the time in the bit-at-a-time CRC-32 loop. The replacement folds
eight bytes per step through eight 256-entry tables built at compile time
(8 KiB of constants). Bytes are assembled with shifts, so the result does not
depend on host byte order, and the tail uses the first table.

Counts are per iteration from the process counters, differenced between two
iteration counts to remove startup. All experiments dated 2026-12-27 used
Apple Clang 21 with `-O3 -DNDEBUG` on an Apple M3 Max that was also running
other work.

| Benchmark | Instructions before | After | Cycles before | After |
| --- | ---: | ---: | ---: | ---: |
| `persistence/save_dense_512x512_2_fields` | 43.98 M | 15.26 M | 35.11 M | 3.30 M |
| `persistence/load_dense_512x512_2_fields` | 37.46 M | 9.30 M | 35.56 M | 4.51 M |

The old loop depended on each previous bit, so cycles fell further than
instructions. Hardware CRC instructions were not tried: the x86 one uses a
different polynomial, and a carry-less multiply path would need runtime
dispatch.

A test compares the result with the bitwise definition for every length up
to 41 bytes past the checksum slot and from an odd address. Reading the
wrong table for one byte position fails it and the golden-archive test.

## 2026-12-22 - Seeded weighted routes on unit-cost floors

Compared the original shortcuts, skipping both for seeded heap A*, an
initial direct attempt keyed by endpoint index and the final version
ranking absolute lane coordinates. Counts are median retired instructions
per search over five warm batches of 1,024 queries (seeds 1 through 1,024),
using a process counter on arm64 with Clang 21, `-O3 -DNDEBUG`, reserved
scratch, 4×4 chunks and unit entry costs. The 256-tile blocked line used
16 seeds per batch. Mean expansions were the same across versions. Direct
hits report path nodes, so equal counts can hide heap work.

| Map | Original | Heap only | Initial direct | Final | Expanded |
| --- | ---: | ---: | ---: | ---: | ---: |
| Open 16×16 | 1,622 | 28,797 | 3,065 | 3,310 | 31 |
| Open 64×64 | 6,166 | 139,129 | 11,819 | 12,709 | 127 |
| Open 256×256 | 24,214 | 623,205 | 46,608 | 50,059 | 511 |
| Four-wide turn | 6,166 | 117,464 | 6,818 | 7,191 | 127 |
| Reverse turn | 6,390 | 117,187 | 6,470 | 6,719 | 127 |
| Two-gap barrier | 14,406 | 13,185 | 13,774 | 13,806 | 17 |
| Single blocker | 1,017 | 8,428 | 8,903 | 8,916 | 10 |
| Blocked line, 256 tiles | 24,813 | 314,704 | 325,295 | 326,466 | 258 |

Squares run corner to corner. The turn keeps rows 0–3 and columns 60–63
of the 64×64 square. The 8×8 barrier and blocker tests run from (0, 3)
to (7, 3), with gaps at rows 1 and 5 in column 3 or just (3, 3) blocked.
The long line runs from (0, 128) to (255, 128) with (128, 128) blocked.
Seeded detours use the heap to vary the chosen side. The long line
reaches 767 nodes versus 258 originally and costs about 13× as much.

Rejected heap-only search. Eight queued weighted replans across the
256×256 square took 5.01 million instructions including enqueue and route
copy, against 214 thousand originally and 393 thousand with the initial
direct attempt. On the turn the same comparison was 946, 55 and 61
thousand. These batch figures predate the final lane selection.

Both the original and heap-only versions put all seeds in a single lane
at each arm's midpoint. Axis-only width probes could follow a side branch,
putting up to 885 of 1,000 crossings in one lane on a separate four-wide
branched corridor. Inward probes reduced the largest share to 265 in the
initial direct attempt. On the simple turn, 1,024 seeds with one shared
start and goal then split 248/263/244/269 at x=32 and 244/275/254/251
at y=32 in either direction.

### Ordered starts and repeated replans

That shared start hid a failure. With 16×16 chunks, agent i starting at
(i, 0) for i from 0 to 15 and a shared goal (63, 63), XOR of tile index
and seed could cancel out. With base 4095, first crossings at x=30 went
from 16/0/0/0 to 3/4/5/4 after mixing the seed with the axis and ranking
absolute coordinates. A small group can still skew. Base 63 gave 0/9/3/4.

For 1,024 walks from (0, 0) to (63, 63) with base `0x434f4c4f4e59`,
replanned every K steps, the initial attempt put 999 in one row at K=8.
Ranking coordinates alone preserved the first lane but still put 860 in
one column. Trying the longer axis first on every replan caused 46 mean
bends on open floor at K=1. Instead, when both probes reach the opposite
endpoint, prefer one long run along the selected lane. The table records
first crossings on the walked turn and mean bends on both maps.

| K | Rows at x=50 | Columns at y=50 | Turn bends | Open bends |
| --- | --- | --- | ---: | ---: |
| Once | 255/259/258/252 | 241/255/242/286 | 2.47 | 1.96 |
| 32 | 255/259/258/252 | 241/255/242/286 | 2.47 | 2.87 |
| 16 | 255/259/258/252 | 241/255/242/286 | 2.47 | 3.36 |
| 8 | 255/259/258/252 | 226/255/248/295 | 2.99 | 3.85 |
| 4 | 255/259/258/252 | 207/259/254/304 | 3.18 | 4.33 |
| 1 | 255/259/258/252 | 241/255/242/286 | 3.55 | 5.08 |

The final selection adds about 7% to the initial 256×256 open search.
Probing, ranking and verifying at most two direct attempts remain linear
in Manhattan distance. Other geometries and heap fallback can still
concentrate traffic. At entry cost two, all 256 test walks used one row.

Doorways cost more than the initial attempt because more queries fall back
to the heap. On a 64×64 map split by a wall at x=31 with one opening,
instructions per seeded search were:

| Opening and request | Initial direct | Final | Heap only |
| --- | ---: | ---: | ---: |
| 3 wide, (2, 2) to (61, 29) | 214,878 | 239,578 | 255,758 |
| 3 wide, (2, 16) to (61, 20) | 81,088 | 102,016 | 153,580 |
| 8 wide, (2, 2) to (61, 29) | 114,649 | 161,632 | 208,831 |
| 8 wide, (2, 16) to (61, 20) | 18,503 | 27,634 | 95,711 |

Final zero-seed searches retired 1,597, 6,045 and 23,709 instructions
on the three squares, against 1,622, 6,166 and 24,214 originally.
Zero-seed result and diagnostic counter digests matched the original on
all three planes, 3D, sparse, hex, diagonal and special-transition cases.

## 2026-12-21 - Reuse native grid candidates in navigation

Accepted for experimental navigation. The forward cursor already gives the
edge ID and selects a candidate with its cost multiplier. Only reverse
lookups need to recover the forward ordinal from the other endpoint. A
candidate with no corner cells needs no further geometric probe. Diagonals
still use the transition model for sparse and blocked corner decisions.

On 2c44e0b7, edge retrieval accounted for 1,523 of 4,091 forward street
samples. Of these, 901 fell on candidate selection, forward identity lookup
and clearance lookup. Removing just the default-step clearance scan gave
65.82 million instructions per route. Reusing the forward ordinal and
multiplier alone gave 66.94 million. Combining them gave 58.50 million.
Unpacking tile keys directly gave 58.43 million, too close to justify
changing world access. Skipping repeated domain degree calls for snapshots
without connections gave 55.43 million but could suppress a custom domain
exception. Both changes were left out.

The table compares the baseline with the final candidate using the same
layouts as the dense label experiment. Each value is the median of three
process instruction estimates in millions per query, two passes of 32
requests per sample. Each query used default limits on a prepared snapshot.
Reverse queries export full guidance. The shared M3 Max ran Apple Clang 21
with C++20 and `-O3 -DNDEBUG`. Counter calibration previously overcounted by
up to 9.33%, so small changes including the reverse deltas are inconclusive.

| Grid | Forward before | After | Reverse before | After |
| --- | ---: | ---: | ---: | ---: |
| Street | 72.06 | 58.97 | 82.55 | 79.14 |
| Gallery | 1.98 | 1.65 | 2.88 | 2.71 |
| Open | 2.82 | 2.36 | 3.90 | 3.74 |

Across seven batches of 20,000 default-limit queries, median instructions
for the four-tile grid route fell from 136,222 to 111,475. The 17-node
bidirectional chain and the same chain on a 65,536-node graph stayed within
1% in both directions. All 256 forward and reverse grid requests including
the disconnected control matched on results, work and settlement counts.

The first street request in the optimized Apple silicon guard measured
9.35–9.46× stable A* before and 7.49–7.62× after across eight process
medians. A 10× ceiling leaves 31% above the highest new median. That margin
precludes reliably detecting a return to the previous baseline.

## 2026-12-20 - Dense navigation labels and connection rows

Accepted for experimental navigation. Replace ordered label, guidance and
snapshot trees with reserved linear-probing indexes and contiguous values.
Keep connections in input order within forward and reverse rows. Check the
identity directly for single-domain snapshots. Hashing even that single
domain gave a 10.61× instruction ratio against stable grid A* on the first
street request. The direct identity check brought it to 9.11× with
snapshot-sized labels; the final growing labels measured about 9.3×. The
ordered baseline measured 13.51×.

The table gives approximate millions of instructions per request on an M3
Max with Apple Clang 21, C++20, `-O3 -DNDEBUG`. Compare 713f6c67 with
this change. Each cell is the median of three process-counter deltas over two
passes of 32 requests. Each pass used the same prepared unit grid snapshot,
a fresh query with default limits and a warmed stable A* scratch buffer.
The host was busy. The macOS process instruction counter overcounted a
calibration loop by up to 9.33%. Small differences are inconclusive.

| Grid | Forward before | After | Reverse before | After | A* after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Open | 3.52 | 2.81 | 5.37 | 3.86 | 0.0024 |
| Gallery | 2.39 | 1.99 | 3.93 | 2.86 | 0.0052 |
| Street | 104.20 | 72.07 | 130.70 | 83.31 | 7.97 |

The 256×96 street forces a detour through five alternating gaps. Stable
A* used about 7.98 million instructions before the change. The two small
80×32 layouts allow direct and plane-gap shortcuts respectively, bypassing
the stable frontier. Navigation still runs Dijkstra there. The open case
remains over a thousand times as expensive by this measure. No shortcut
was added. Forward routes never export reverse guidance.

Reserving for the default 65,536 labels initialized a 1 MiB index even
on a 17-node chain. Sizing the index to the snapshot fixed that case but
still cost about 92,000 instructions for a 17-label forward search on a
65,536-node graph. Starting with 32 labels and doubling up to the limit
avoids both costs. On the street, doubling added about 2.2% to 3.5% to
the snapshot-sized trial's 70.54 million instructions per route, and about
11% to its CPU time in an interleaved same-session comparison. A 4× growth
factor recovered most of that CPU in a scratch prototype but was not
adopted or tested here.

Both graph sizes below use the same reachable 17-node bidirectional chain.
The open grid route spans four tiles. All use default limits. Each cell
gives the median of nine runs per revision, each reporting the median of
seven batches of 20,000 queries. CPU time combines process user and system
time in microseconds per query (24 Mach ticks per µs on this host).
Run-to-run variation limits the precision of small CPU differences.

| Query | Instructions before | After | CPU µs before | After |
| --- | ---: | ---: | ---: | ---: |
| 17 nodes, forward | 29,760 | 24,323 | 2.47 | 2.16 |
| 17 nodes, reverse | 32,864 | 25,096 | 2.81 | 2.05 |
| 65,536 nodes, forward | 29,773 | 24,246 | 2.65 | 2.41 |
| 65,536 nodes, reverse | 32,546 | 24,636 | 3.30 | 1.99 |
| 256×96 grid, forward | 151,032 | 135,254 | 13.85 | 12.07 |

The 17-label result retains a 512-byte index alongside 1,632 bytes of
logical payload. In a directed chain, searches reaching 1, 9 and 32 labels
allocated nothing after initialization. Reaching 513 labels took five
growth items, each allocating two arrays. Reverse guidance allocated two
more arrays at the final empty pop. The previous implementation made
513 forward and 1,026 reverse allocations on that chain.
The advisory `lab/navigation/grid_route_*` cases isolate one prepared
256×96 route on open and staggered layouts. No benchmark ceilings changed.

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
