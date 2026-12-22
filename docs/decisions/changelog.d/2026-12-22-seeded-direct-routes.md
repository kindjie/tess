## 2026-12-22 - Spread equal-cost weighted routes before heap search

Dense orthogonal searches returned the first unit-cost axis order or
parallel detour before consulting the seed. Sending every seeded query to
the heap fixed open-floor variation but concentrated traffic in one lane
on each arm of a bend and substantially increased replan work.

Keep a bounded direct attempt for nonzero seeds. Rank absolute lane
coordinates after mixing the seed with the axis. Using the current tile
index could cancel consecutive agent seeds and redraw lanes on every
replan. When both probes run clear, prefer one long run in a single lane
to avoid drifting into the goal column early. Verify every orthogonal
step for passability and unit cost to attain the Manhattan lower bound.

On failure, let seeded A* resolve the route, including competing parallel
detours. A single blocker on a 256-tile line raised the instruction count
from about 25 thousand to 326 thousand per query. Accept that cost for
seeded searches so both detour sides remain available. Leave zero-seed
shortcuts and heap ordering unchanged.

Consumers replaying seeded routes across versions may see different paths
and node counts. Optimal costs and the public API are unchanged.
