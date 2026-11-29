- Fixed `PathRequestRuntime::reserve_path_nodes` leaving published results
  viewing freed storage. Growing path storage now rebinds the published
  batch, so `result()`, `try_result()` and `results()` return valid paths
  after a reserve. A `PathResult` copied before the growth, and a `results()`
  or `requests()` span borrowed before `reserve_requests` grows the batch
  arrays, must still be fetched again; the documentation now says so.
- Fixed weighted route products, portal route products and cached portal
  segments staying valid after an edit to a clearance tile of a diagonal
  step. A diagonal that crosses a chunk boundary under a corner rule now
  also depends on the chunks holding its two side tiles, so
  `weighted_route_product_path`, `weighted_portal_route_product_path` and
  segment-cache lookups stop serving a corner cut that a fresh search
  rejects. Dependency sets for such routes can hold up to two more chunks per
  chunk-crossing diagonal.
- Fixed `ContentVersionDependencies::is_valid` reading outside a world's
  chunk metadata. A dependency key the queried world does not contain now
  makes the set invalid, so reading a dense route or field product against a
  smaller world returns `NotComputed` instead of indexing out of bounds.
- Fixed weighted route and portal route products replaying `Found` against
  a world of another shape whose chunk keys and content versions happened
  to match. A product is now bound to the shape it was built for and is
  `NotComputed` against any other. Two worlds of the same shape are still
  indistinguishable to a product, so keep one product per world.
- Fixed weighted route and portal route products staying replayable after a
  build that an exception interrupted during dependency capture. The
  product's status is now published only after the whole dependency set is
  captured, so an abandoned build replays as `NotComputed` instead of
  serving a route guarded by a partial set.
- Fixed `UnitRouteCache` in `ScopedFeasible` mode reading chunk metadata
  outside a world when one cache was reused for a second, smaller world. An
  entry that recorded a chunk the queried world does not hold is now
  retired at validation.
- Fixed `WeightedPortalSegmentCache` lookups on a sparse world reading
  metadata for an evicted chunk. A cached segment now misses once a chunk it
  depends on is evicted, and keeps missing after that chunk is
  rematerialized, including when the new page reports the old content
  version.
- Fixed weighted route and portal route products reporting `cost_scale` 1
  for diagonal movement classes. Built and replayed results now report the
  resolved model's scale, matching `weighted_astar_path`. Costs were already
  in the model's ticks; callers that divided by the reported scale were
  overcharging.
- Fixed `build_weighted_portal_route_product` stitching a wrong route when
  the waypoint span viewed the `PathScratch` passed to the same call. Both
  overloads now stitch from the product's own copy of the waypoints.
- Fixed `distance_field_path` and `weighted_distance_field_path` indexing
  past the scratch when it was built for a world with different node
  arrays: another shape, the other residency policy, or a sparse world of
  another capacity. A sparse build sizes its arrays by residency capacity,
  so a dense world of the same shape could read beyond them. The readers
  now return `NotComputed`, as documented for mismatched scratch. A field
  read against another world with the same shape, residency policy and
  capacity is still accepted; the path architecture note now states what
  such a read can and cannot claim.
- Fixed distance-field scratch accepting a build that an exception
  interrupted. A flood abandoned by a throwing transition provider or a
  failed allocation now reads as `NotComputed` instead of reconstructing a
  route from tentative labels.
- Fixed `PathScratch` treating itself as sized after an allocation failure
  part-way through growing its node arrays. A retried search now sizes every
  array again instead of indexing one that never grew.
