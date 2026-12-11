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
