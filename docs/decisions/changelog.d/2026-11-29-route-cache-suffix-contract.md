## 2026-11-29 - Suffix reuse stays; the route cache promises cost, not tiles

- The unit route cache answers a request whose start lies on a stored
  same-goal route with that route's tail. The tail is optimal, so the
  served route has the cost a fresh search would find and every step is
  legal. It is not always the tile sequence a fresh search from that start
  would return: several routes share the optimal cost, the stored one was
  chosen by a search from another start, and A* breaks ties by its own
  expansion order. The documentation promised identity; the code never
  delivered it on a map with obstacles.
- Suffix reuse stays. It is a measured speed-up for agents converging on a
  shared goal, and the route it serves is as good as the fresh one by every
  measure the planner optimizes. Removing it, or re-searching to confirm
  identity, would give up the reuse to preserve a property most consumers
  do not need.
- The contract is corrected instead. A cached unit route is cost-identical
  to recomputation and legal on the current world; an exact-key hit returns
  the stored route; a suffix hit can return a different tile sequence of
  the same cost, so routes can depend on what the cache has seen.
- A consumer that needs routes independent of cache history (lockstep or
  replay across peers, save and load) sets
  `PathRuntimeCachePolicy::max_route_entries` to 0. A zero cap stores
  nothing, and lowering the cap drops existing entries before the next
  lookup, so no request is served from a stored route. No separate
  suffix-reuse switch was added: it would be new configuration for a need
  the existing cap already meets.
