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
