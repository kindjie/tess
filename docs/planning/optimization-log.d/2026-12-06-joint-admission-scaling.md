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
