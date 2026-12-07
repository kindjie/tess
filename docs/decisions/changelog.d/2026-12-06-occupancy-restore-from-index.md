## 2026-12-06 - Occupancy is restored from the index by an explicit call

A `SparseResidentWorld` rematerializes an evicted chunk on a
value-initialized page, so a chunk that is evicted and rematerialized
under on-board agents comes back with clear occupancy bits while the
`TileOccupancyIndex` still maps those agents.
Movement validation reads the field, so it can admit a second agent onto
such a tile. Since 1.1 this was a documented application duty with no
library support: the index has no public iteration, so an application had
to walk its own agent store to set the bits again.

`restore_occupancy_from_index` now does that in one pass over the index.
It is a free function the application calls, not something the pipeline
does on its own.

- **Not automatic.** The world does not know the index, and
  `ensure_resident` returns only a handle. Detecting rematerialization
  inside the movement entry points would add a residency comparison to
  every call. Every sparse consumer would pay that, including one that
  keeps its agent chunks resident and never needs the repair. It would
  also change what an existing call does. An explicit call costs nothing
  when it is not made.
- **Whole index, not one chunk.** The table is keyed by tile hash and has
  no per-chunk structure, so restoring one chunk scans the same slots as
  restoring all of them. One entry point that covers every resident chunk
  is the cheaper call after a batch of `ensure_resident` calls.
- **Only clear bits are written.** A set bit may belong to a non-agent
  source the index never sees, and the function has no reason to touch
  it. The return value is the number of bits written, which is also the
  number of dirty marks when a mask is given.
- **No public iteration over the index.** The visit order follows the
  table layout, which depends on capacity and history. Exposing it would
  invite simulation results that depend on that order. The function
  reaches the slots through a `detail` access type; the order cannot
  affect its result, because setting bits commutes.
- **Agent occupancy only.** The library can restore the bits of indexed
  agents because the index holds the authoritative copy. Occupancy an
  application sets from other sources shares the field but has no copy in
  the library, so it is the application's to refill, like the page's
  other fields.

The function works on an always-resident world too, where it only repairs
bits the application cleared itself.
