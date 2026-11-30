## 2026-11-29 - Path products validate what a replay reads

- Segment caching stays available on sparse worlds and is made correct
  there, instead of being constrained to dense worlds at compile time. The
  class view of `WeightedPortalSegmentCache` has always accepted any world
  type, so a static restriction would stop existing sparse callers from
  compiling within the 1.x line. `ContentVersionDependencies` now records a
  residency generation beside each sparse dependency and validates through
  the checked metadata lookups. Rematerialization restarts a chunk's content
  version, so the version alone cannot identify a page; the generation can.
  Dense validation gains one bounds compare per call: the set records one
  past its largest key at capture, so a world that lacks any recorded key
  is rejected before the walk and the walk itself stays unchecked. Sparse
  validation keeps its single directory probe per dependency and adds one
  generation compare. The generations live in a parallel vector that stays
  empty for dense captures, so each dependency set grows by one vector
  header and one integer, and dense captures allocate nothing more.
- Route, portal-route and cached-segment dependencies follow the path: each
  chunk the path enters, plus the clearance chunks of a diagonal step only
  where that step crosses a chunk boundary, because a diagonal inside one
  chunk reads both side tiles from that chunk. The clearance tiles come from
  the candidate enumeration the search itself uses, so the capture cannot
  drift from the model. The field-product collector's whole-neighborhood
  rule was not reused as written: it marks a per-chunk `seen` array sized to
  the world and would invalidate a route on edits to chunks it only passes
  beside. Deduplication remains the existing newest-first scan of the
  dependency list, bounded by chunk crossings times distinct chunks.
- A distance-field scratch is bound to the node layout and node-array
  size it was built with, not to a world object or to world content. The
  layout is the shape together with the residency policy: a dense world
  indexes labels by tile key and a sparse world by resident slot. The size
  is checked separately because the shape does not decide it; a sparse
  world sizes its arrays by residency capacity, so a dense world of the
  same shape would otherwise index past a sparse build. The readers pay
  one identity compare and one size compare per read. Binding to the
  world's address would reject a legitimate read after a world is moved or
  copied, and binding to content would need a per-read scan of content
  versions, so neither was added. A field read after an edit, or against
  another world with the same shape, residency policy and capacity, is
  therefore still descended as it stands. Every step is checked against
  the queried world, which keeps a `Found` route legal and its cost true,
  but the route may not be the shortest and an unreached start can report
  a `NoPath` that is false for the queried world. The architecture note
  states that hazard and no longer says such scratch makes no reachability
  claim.
- Route and portal products carry a shape identity beside their
  dependencies. Chunk keys and content versions do not identify a shape:
  untouched worlds agree on every version and a small world's keys exist
  in a larger one. One compare per replay rejects another shape. The same
  compare was not extended to world identity, for the reason given for
  scratch fields.
- Product builders publish their status after dependency capture returns,
  including for failure results. Capture allocates, and a status published
  first would leave a replayable product guarded by a partial dependency
  set if that allocation failed.
- `UnitRouteCache` scoped validation uses the checked metadata lookup and
  retires an entry whose recorded chunk the queried world does not hold.
  One cache per world remains the documented use; the change only makes
  the misuse fail safely.
- A field build becomes readable at one point, when it publishes its final
  status. The readers already tested that flag, so a build abandoned by an
  exception is rejected without a new check on the read path.
- `PathRequestRuntime::reserve_path_nodes` rebinds the published batch
  after growth rather than documenting reserve as invalidating it. Hosts
  size the next frame's reserve from the current statistics before they
  finish consuming results, and the rebinding pass is linear in the result
  count and runs only when storage actually moves.
- `PathScratch` uses one of its four parallel arrays as the readiness
  marker, emptied before growth and sized last. This keeps the per-query
  check at the single size compare it already was.
