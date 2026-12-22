## 2026-12-22 - Seeded weighted routes on unit-cost floors

Compared the original shortcuts, skipping both for seeded heap A*, and
a seeded direct attempt with heap fallback. Counts are median retired
instructions per search over five warm batches of 1,024 queries (seeds
1 through 1,024), using a process counter on arm64 with Clang 21,
`-O3 -DNDEBUG`, reserved scratch, 4×4 chunks and unit entry costs.
The last column gives mean reported expansions for all three versions.
Direct hits report path nodes, so equal counts can hide heap work.

| Map | Original | Heap only | Seeded direct | Expanded |
| --- | ---: | ---: | ---: | ---: |
| Open 16×16 | 1,622 | 28,797 | 3,065 | 31 |
| Open 64×64 | 6,166 | 139,129 | 11,815 | 127 |
| Open 256×256 | 24,214 | 623,205 | 46,578 | 511 |
| Four-wide turn | 6,166 | 117,464 | 6,816 | 127 |
| Reverse turn | 6,390 | 117,187 | 6,470 | 127 |
| Two-gap barrier | 14,406 | 13,185 | 13,774 | 17 |
| Single blocker | 1,017 | 8,428 | 8,903 | 10 |

Squares run corner to corner. The turn keeps only rows 0–3 and columns
60–63 of the 64×64 square. The last two rows use the 8×8 path tests from
(0, 3) to (7, 3), with gaps at rows 1 and 5 in column 3 or just (3, 3)
blocked. The single blocker now pays for heap search to vary the detour.

Rejected heap-only search. Eight queued weighted replans across the
256×256 square took 5.01 million instructions including enqueue and route
copy, against 214 thousand originally and 393 thousand with seeded direct
routes. On the turn, the same comparison was 946, 55 and 61 thousand.
These are work counts, not frame times.

Both the original and heap-only versions put all seeds in a single lane
at each arm's midpoint. Accepted inward probes from both endpoints.
In either direction, first crossings at x=32 split 248/263/244/269 by
row, and at y=32 split 244/275/254/251 by column. Axis-only width probes
could follow a side branch, putting up to 885 of 1,000 crossings in one
lane on a separate four-wide branched corridor. Inward probes reduced
the largest share to 265. Other geometries can still concentrate traffic.

Zero-seed searches retired 1,599, 6,047 and 23,715 instructions on the
three squares, against 1,622, 6,166 and 24,214 originally. Across these
fixtures no zero-seed case increased. Compared explicit zero and default
results against the original on all endpoint pairs of the open, two-gap
and single-blocker 8×8 maps and the five larger requests. All 24,586
results matched in status, cost, scale, both node counts and coordinates.
