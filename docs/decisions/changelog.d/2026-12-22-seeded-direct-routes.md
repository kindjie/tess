## 2026-12-22 - Spread equal-cost weighted routes before heap search

Dense orthogonal searches returned the first unit-cost axis order or
parallel detour before consulting the seed. Sending every seeded query to
the heap fixed open-floor variation but concentrated traffic in one lane
on each arm of a bend and substantially increased replan work.

Keep a bounded direct attempt for nonzero seeds. Pick lanes from both
ends of a planar request and verify the whole monotone route. Every step
must be passable and cost one, so the total attains the Manhattan lower
bound. On failure, let seeded A* resolve the route, including competing
parallel detours. Leave zero-seed shortcuts and heap ordering unchanged.

Consumers replaying seeded routes across versions may see different paths
and node counts. Optimal costs and the public API are unchanged.
