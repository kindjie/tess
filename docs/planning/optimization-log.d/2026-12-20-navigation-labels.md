## 2026-12-20 - Dense navigation labels and connection rows

Accepted for experimental navigation. Replace ordered label, guidance and
snapshot trees with reserved linear-probing indexes and contiguous values.
Keep connections in input order within forward and reverse rows. Check the
identity directly for single-domain snapshots. Hashing even that single
domain gave a 10.61× instruction ratio against stable grid A* on the first
street request. The direct identity check brought it to 9.11×. The ordered
baseline measured 13.51×.

The table gives approximate millions of instructions per request on an M3
Max with Apple Clang 21, C++20, `-O3 -DNDEBUG`. Compare 713f6c67 with
this change. Each cell is the median of three process-counter deltas over two
passes of 32 requests. Each pass used the same prepared unit grid snapshot,
a fresh query with default limits and a warmed stable A* scratch buffer.
The host was busy. The macOS process instruction counter overcounted a
calibration loop by up to 9.33%. Small differences are inconclusive.

| Grid | Route before | Route after | Reverse before | Reverse after | A* after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Open | 3.52 | 2.74 | 5.37 | 3.73 | 0.0024 |
| Gallery | 2.39 | 1.91 | 3.93 | 2.81 | 0.0053 |
| Street | 104.20 | 70.54 | 130.70 | 80.93 | 8.08 |

The 256×96 street forces a detour through five alternating gaps. Stable
A* used about 7.98 million instructions before the change. The two small
80×32 layouts allow direct and plane-gap shortcuts respectively, bypassing
the stable frontier. Navigation still runs Dijkstra there. The open case
remains over a thousand times as expensive by this measure. No shortcut
was added. Forward routes never export reverse guidance.

Reserving to the default 65,536 labels initialized a 1 MiB index even on
a 17-node bidirectional chain. That trial took about 93 thousand instructions
forward and 160 thousand in reverse. Reject that policy. Size labels from
the snapshot when possible and reserve guidance only for reached labels.

On the same chain with default limits, each cell below takes the median
of three interleaved runs, each reporting the median of seven batches of
20,000 fresh queries. CPU ticks measure process user and system time on
this host. Load varied considerably, so treat the ticks as a check for
large regressions. The instruction estimates also fell in both directions.

| Query | Instructions before | After | CPU ticks before | After |
| --- | ---: | ---: | ---: | ---: |
| Forward | 30,104 | 24,432 | 100.6 | 80.3 |
| Reverse | 33,375 | 25,253 | 112.6 | 70.8 |

The 17-label result retains a 512-byte index alongside 1,632 bytes of
logical payload. In the allocation test, routes of 0, 8 and 512 edges
went from 1, 9 and 513 allocations after initialization to zero. Full
reverse guidance went from 1,026 to two allocations on this build.
The advisory `lab/navigation/grid_route_*` cases isolate one prepared
256×96 route on open and staggered layouts. No benchmark ceilings changed.
