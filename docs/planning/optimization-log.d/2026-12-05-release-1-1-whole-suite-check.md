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
