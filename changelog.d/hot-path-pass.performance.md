- Checksumming world archives folds eight bytes at a time. Saving or loading
  a dense archive takes 87–91% fewer CPU cycles in the benchmarks. Archive
  bytes and checksums are unchanged.
- Orthogonal grid searches and field builds reuse the current chunk for
  neighbors inside it. In the 512×512 benchmarks, unit-cost A\* through rooms
  takes about 26% fewer cycles, weighted field builds 17% fewer and weighted
  A\* 6% fewer. Routes, costs and node counts are unchanged.
- Updating a region graph after an edit merges the rebuilt portals into the
  retained ones instead of sorting them all. Updating one chunk of a
  512×512 world takes 62% fewer cycles.
- `resolve_local_moves` no longer keeps a second sorted list of claims, so
  its cost is no longer quadratic in the number of requests.
