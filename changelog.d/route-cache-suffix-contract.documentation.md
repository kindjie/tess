- Corrected the unit route cache contract. The `UnitRouteStaleness`
  comment, the pathfinding note, and the integration policy's determinism
  section said a route served under the default `WholeWorldExact` policy is
  identical to fresh recomputation. It is cost-identical and legal on the
  current world, and an exact-key hit returns the stored route, but a
  same-goal suffix hit can return a different tile sequence of the same
  cost than a fresh search would, so routes can depend on what the cache
  has seen. A consumer that needs routes independent of cache history
  (lockstep or replay across peers, save and load) disables the route
  cache by setting `PathRuntimeCachePolicy::max_route_entries` to 0.
  Behaviour is unchanged.
