## 2026-12-27 - Merge rebuilt portals into a region graph

Accepted. After an edit, `update_region_graph` removed the portals of the
rebuilt chunks, appended the new ones and stable-sorted the whole list. About
two thirds of a single-chunk update went to that sort. The retained portals
keep their order and the new ones are appended by ascending chunk, so both
parts are already sorted and `std::inplace_merge` gives the same order. This
relies on every new portal starting in the chunk being rebuilt; provider
edges that do not are already dropped.

`topology/region_graph_update_single_chunk_512x512` went from 6.89 to 3.53
million instructions and from 2.68 to 1.03 million cycles per update,
measured as in the archive CRC entry of the same date. `std::inplace_merge`
may allocate a temporary buffer, as `std::stable_sort` did.

Existing tests compare updated graphs with freshly built ones, including
providers that emit edges for chunks they do not own.
