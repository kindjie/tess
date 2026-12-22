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
