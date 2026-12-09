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
