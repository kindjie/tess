# tess_path_product_test

- `tess_path_product_test`: pins resolved-model and provider identity for path
  products and caches, plus replay dependency invalidation. A `NoPath` product
  depends on every chunk because any edit may disprove the failure; a distance
  field also depends on the blocked frontier, so opening a sealed neighbor
  invalidates it. Invalid automatic-portal endpoints depend only on their
  endpoint chunks, so unrelated edits preserve replay while endpoint edits
  invalidate it. Empty dependency sets are never valid, and rebuilding a
  portal product from its own `waypoints()` span must be alias-safe.
- Clearance dependencies are checked on a diagonal that crosses a chunk
  corner, where both side tiles lie in chunks the path never enters. The
  automatic chunk-portal builder is left out of that case on purpose: it may
  route the same request through an orthogonal crossing, which reads no
  clearance. Dependency counts pin both directions of the rule: clearance
  chunks are added at a crossing, and a run along a chunk border adds none.
- The sparse segment cases reload a chunk without marking it, so the new
  page repeats the evicted page's content version; only the residency
  generation tells them apart. The smaller-world case relies on validation
  rejecting an out-of-world key before the readers' own shape checks run.
- The cross-shape replay case leaves both worlds unedited on purpose: every
  content version is then equal, and the small world's chunk keys all exist
  in the large one, so only the product's shape binding can reject it.
- The cross-shape store case uses a transposed shape so tile, chunk and
  local-tile counts all match; only the shape and chunk extents differ.
