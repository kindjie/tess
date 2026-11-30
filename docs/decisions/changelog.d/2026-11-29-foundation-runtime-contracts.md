## 2026-11-29 - Foundation runtime contracts

- Region-graph builds and incremental updates discard out-of-neighborhood
  provider transitions during derivation. The same rule governs sparse
  missing-topology flags. Adjacency construction fails fast if a stored
  portal endpoint has no valid region index.
- FIFO, queued coalescing, and dirty-bit drains publish claimed tasks.
  Pending observations include those tasks until each completes, throws,
  or returns to pending storage.
- Occupancy moves fail fast when the source lacks the expected non-null
  entity. Destination preconditions use debug assertions. Runtime block
  dispatch fails fast for invalid write policies and incompatible views.
- Sparse capacity is bounded by the shape's chunk count. The requested
  byte budget remains available through `byte_budget()`.
- Type identity uses a writable, constant-initialized byte per tag so
  linkers can fold read-only data without merging the tokens.
