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
