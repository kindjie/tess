## 2026-12-27 - Face steps reuse the origin's chunk

Accepted. In the colony, congestion and tower demos nearly all the time was
in weighted A\*, and 55–70% of that was the transition model. Each of the six
face neighbors was resolved from its coordinate, although most lie in the
same chunk as the origin.

For orthogonal lattices with default steps, the model now resolves the origin
once. A neighbor inside the chunk takes the origin's page and adds one axis
stride to its local ID and tile key. Only a step across a chunk boundary
resolves a coordinate and looks up a page. Neighbor order, probes,
node counts and the calls into a movement class are the same as before.

Ratios are after divided by before, measured as in the archive CRC entry of
the same date.

| Benchmark | Instructions | Cycles |
| --- | ---: | ---: |
| `path/astar_room_portals_512x512` | 0.800 | 0.744 |
| `path/weighted_field_product_build_8_goal_open_512x512` | 0.805 | 0.835 |
| `path/resolved_stair_provider_open_128x128x2` | 0.864 | 0.889 |
| `path/weighted_astar_batch_100_mixed_512x512` | 0.899 | 0.938 |
| `path/weighted_astar_room_portals_512x512` | 0.903 | 0.940 |
| `path/weighted_astar_sparse_blockers_512x512` | 0.894 | 0.942 |
| `path/weighted_field_product_replay_open_512x512` | 0.933 | 1.002 |

One headless run of each demo, whole process, with all four changes of this
date applied, went from 4,719 to 3,575 million cycles for the colony, 679 to
604 for the tower and 105 to 103 for the traffic demo, which spends its time
elsewhere.

Two variants were rejected:

- Leaving the inlining decision to the compiler. Clang outlined the emit
  helper together with the caller's callback, and weighted field-product
  replay retired 61–64% more instructions and took twice as long. Splitting
  the helper into separate same-chunk and cross-chunk calls did the same.
  The helper is therefore forced inline.
- Testing for an already closed tile before reading its fields in weighted
  A\*. It retired fewer instructions but took 14% more cycles on the
  congestion maze, where that branch is poorly predicted.

The tests compare every probe of every tile, forward and reverse, with a
direct reading of the world for five chunk layouts and a partly resident
sparse world.
