- `UnitRouteStaleness::WholeWorldExactKeyOnly`, a third mode for the unit
  route cache. It keeps the whole-world invalidation of `WholeWorldExact`
  and serves exact `(start, goal)` hits only, so a cached route has the
  tile sequence a search returns and does not depend on earlier requests.
  Select it through `PathRuntimeCachePolicy::unit_route_staleness` or
  `UnitRouteCache::set_staleness`. Until now a unit-cost model without
  special transitions, the kind that gets suffix hits, had that
  independence only with the cache disabled by a zero entry cap. The
  default is unchanged. A consumer that switches exhaustively over
  `UnitRouteStaleness` needs a case for the new value.
