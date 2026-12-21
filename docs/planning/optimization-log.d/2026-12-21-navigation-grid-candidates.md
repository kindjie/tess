## 2026-12-21 - Reuse native grid candidates in navigation

Accepted for experimental navigation. The forward cursor already gives the
edge ID and selects a candidate with its cost multiplier. Only reverse
lookups need to recover the forward ordinal from the other endpoint. A
candidate with no corner cells needs no further geometric probe. Diagonals
still use the transition model for sparse and blocked corner decisions.

On 2c44e0b7, edge retrieval accounted for 1,523 of 4,091 forward street
samples. Of these, 901 fell on candidate selection, forward identity lookup
and clearance lookup. Removing just the default-step clearance scan gave
65.82 million instructions per route. Reusing the forward ordinal and
multiplier alone gave 66.94 million. Combining them gave 58.50 million.
Unpacking tile keys directly gave 58.43 million, too close to justify
changing world access. Skipping repeated domain degree calls for snapshots
without connections gave 55.43 million but could suppress a custom domain
exception. Both changes were left out.

The table compares the baseline with the final candidate using the same
layouts as the dense label experiment. Each value is the median of three
process instruction estimates in millions per query, two passes of 32
requests per sample. Each query used default limits on a prepared snapshot.
Reverse queries export full guidance. The shared M3 Max ran Apple Clang 21
with C++20 and `-O3 -DNDEBUG`. Counter calibration previously overcounted by
up to 9.33%, so small changes including the reverse deltas are inconclusive.

| Grid | Forward before | After | Reverse before | After |
| --- | ---: | ---: | ---: | ---: |
| Street | 72.06 | 58.97 | 82.55 | 79.14 |
| Gallery | 1.98 | 1.65 | 2.88 | 2.71 |
| Open | 2.82 | 2.36 | 3.90 | 3.74 |

Across seven batches of 20,000 default-limit queries, median instructions
for the four-tile grid route fell from 136,222 to 111,475. The 17-node
bidirectional chain and the same chain on a 65,536-node graph stayed within
1% in both directions. All 256 forward and reverse grid requests including
the disconnected control matched on results, work and settlement counts.

The first street request in the optimized Apple silicon guard measured
9.35–9.46× stable A* before and 7.49–7.62× after across eight process
medians. A 10× ceiling leaves 31% above the highest new median. That margin
precludes reliably detecting a return to the previous baseline.
