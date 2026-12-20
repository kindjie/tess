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
491d485e. Each cell is the median of three process-counter deltas over two
passes of 32 requests. Each pass used the same prepared unit grid snapshot,
a fresh query with default limits and a warmed stable A* scratch buffer.
The host was busy. The macOS process instruction counter overcounted a
calibration loop by up to 9.33%. Small differences are inconclusive.

| Grid | Route before | Route after | Reverse before | Reverse after | A* after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Open | 3.52 | 2.81 | 5.37 | 3.85 | 0.0024 |
| Gallery | 2.39 | 1.98 | 3.93 | 2.92 | 0.0052 |
| Street | 104.20 | 71.06 | 130.70 | 81.53 | 8.06 |

The 256×96 street forces a detour through five alternating gaps. Stable
A* used about 7.98 million instructions before the change. The two small
80×32 layouts allow direct and plane-gap shortcuts respectively, bypassing
the stable frontier. Navigation still runs Dijkstra there. The open case
remains over a thousand times as expensive by this measure. No shortcut
was added. Forward routes never export reverse guidance.

The chain test counted 1, 9 and 513 allocations after initialization on
routes of 0, 8 and 512 edges and 1,026 for full reverse guidance. All four
now count zero. The trade-off is upfront slot initialization and reserved
capacity, including for short routes. Each default index uses 1 MiB on this
build. The advisory `lab/navigation/grid_route_*` cases isolate one prepared
256×96 route on open and staggered layouts. No benchmark ceilings changed.
