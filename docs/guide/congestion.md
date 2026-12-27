---
description: >-
  Congestion pricing over the tess cost-field surface: the validated
  two-field recipe, scoped replanning, and its measured boundary.
---

# Congestion pricing

Congestion pricing makes crowded tiles more expensive to weighted
planners. The [congestion lab](../../demo/congestion/) lets you try
nearby-agent pricing and compare it with experimental policies.

!!! info "API used"

    [`tess::movement::OverlayCost`][api-overlay-cost],
    [`tess::PathAgentState`][api-path-agent-state],
    [`tess::PathAgentRoutes`][api-path-agent-routes], and
    [`tess::PathAgentReplanQueue`][api-path-agent-replan-queue].

**Validated caller recipe.** Nearby-agent pricing was tested across
seven scenarios, all 64 supported populations, and two platforms.

**Experimental policies.** The initial screens covered seven scenarios
at 256 and 1,024 agents. Later screens used the lab model and added a
maze. A [two-platform sweep][matrix] tested four alternatives across
all eight scenarios at 16 to 1,024 agents in steps of 16. The results
apply to those configurations.

## The mechanism (all policies share it)

1. Give congestion its own field, separate from terrain, and have the
   movement class read their sum:
   `OverlayCost<FieldCost<TerrainTag>, FieldCost<SurchargeTag>>`.
   Pricing then owns one field outright and never writes the caller's
   terrain.
2. Every four fixed ticks, compute a per-tile **signal** and write
   `min(3, signal)` into the surcharge field. In the single-platform
   screen, four ticks produced a lower aggregate settle-tick ratio than
   eight or sixteen for both cooling policies, and a cap of 3 likewise
   produced a lower aggregate ratio than a cap of 7.
3. Publish the writes as versioned edits: `mark_content_changed` on
   every chunk you touched. Do **not** raise the global pathing-dirty
   flag; request replans only for affected retained routes, as
   described below.
4. When pricing turns off, clear the surcharge field and only then
   force one full replan: every retained route was planned against
   prices, so this single global replan is correct.

Pricing changes route cost, not passability. An existing route
remains valid, although it may no longer be the lowest-cost route.

To keep eligible searches on the bounded-bucket fast path, set
`MaxCost` to at least the maximum terrain cost plus the surcharge cap.
Higher entry costs can trigger a heap-based field build.

If you encode impassable terrain as cost zero, include that in the
passability term as well — `AllOf<Field<PassableTag>,
NotZero<TerrainTag>>`. `OverlayCost` is zero exactly when terrain is
zero, so a surcharge cannot make impassable ground enterable in the
weighted search, but that absorption is a backstop rather than the
whole guard: region labelling and the minimum-step APIs consult the
passability predicate alone, and would otherwise disagree with the
search about the same tile.

A single cost field, with the price written as `1 + min(3, signal)` and
restored by writing 1 everywhere, is a valid shortcut **only** on
uniformly unit terrain — which is what every experiment in this stream
was screened on. On any other map it destroys terrain when pricing
turns on and cannot restore it when pricing turns off, because the
restoring code knows only the uniform value, not the map.

On the unit terrain used in the experiments, a surcharge cap of 3
gives a maximum entry cost of 4. Each charged tile adds to the cost,
so a route can accumulate more than 3 in surcharges.

## Scoped replanning

Global replanning dominated the cost of the initial implementation.
With 1,024 agents and a bounded planning budget, the browser run
showed a saturated planning queue, replanning far from any changed
price, and oscillation between near-equal routes. One recorded policy
fell from about 84 ms to 1.6 ms per tick when replanning was scoped —
about 53x.

Request a replan only when an agent's remaining route crosses a tile
whose price **increased**. Price decreases do not request replanning;
agents consider them during their next ordinary replan. The
experimental helper encodes this:

<!-- tess-snippet: congestion-scope source=examples/congestion_pricing.cc -->
```cpp
// A price change never invalidates a retained route, so only agents
// whose remaining route crosses a price increase are asked to replan.
// Price decreases request nothing; agents consider them during their
// next ordinary replan.
std::size_t scope_replans(std::span<const tess::PathAgentState> agents,
                          const tess::PathAgentRoutes& routes,
                          const PricingState& state,
                          tess::PathAgentReplanQueue& queue) {
  return tess::experimental::request_replans_for_route_crossings(
      agents, routes,
      [&](tess::Coord3 coord) {
        return state.increased[static_cast<std::size_t>(coord.y) * kWidth +
                               static_cast<std::size_t>(coord.x)] != 0;
      },
      queue);
}
```
<!-- /tess-snippet -->

The helper only queues requests. Before movement, drain that queue with
`process_weighted_path_agent_replans` into the tick state's retained routes.
The example budgets one request per agent so the whole wave fits.

The scan starts at the agent's next step, not the tile it occupies: a
tile's cost is charged on entering it, so the occupied tile is already
paid for and a price rise there cannot change what the remaining route
costs. A route that revisits that tile later is still caught, at the
later index.

The helper is experimental and its name may still change. Its
documentation comment specifies the equivalent caller-owned scan.

## The signal menu

The default repricing period is four ticks. Define "stalled" with one
counter per agent: consecutive fixed ticks since its position last changed,
reset on any move. A policy that asks "stalled since the last repricing?"
tests `stall_duration >= reprice_period`. Do not compare positions only at
repricing: an agent that steps away and back looks stalled although it is
moving. The native runner uses the counter by default. The browser lab
still compares positions for some policies, and its counters advance once
per browser call rather than once per fixed tick, so its results can differ
from the tables.

Use `path_agent_goal_outstanding` for stall signals so an unreachable agent
cannot keep a tile expensive indefinitely. All-agent signals such as cooling
check only `has_goal` and can include unreachable agents.

The tables show geometric means relative to canonical routing. Lower
settle-tick ratios mean fewer simulation ticks. Compare policies within
one table, since the scenarios and stall definitions differ. See the
[screening results][screens] for the full comparisons.

**Seven scenarios, 14 cases, no spreading.** Ratios include only cases
with no extra stranded agents. Planning load measures the sum of pending
requests over ticks. Cooling had the lowest settle-tick ratio. Stall-gated
queues stranded more agents than canonical routing in one case.

| Policy | Signal | Settle ticks | Planning load |
|---|---|---:|---:|
| Cooling | Nearby agents with stored heat halved at each repricing | 0.3947 | 5.3× |
| Peaked | +2 on the agent's tile, +1 on its four neighbours | 0.4052 | 5.4× |
| Nearby agents | +1 on the agent's tile and four neighbours | 0.4118 | 5.4× |
| Stalled + cooling | Cooling with only stalled contributors | 0.4209 | 2.0× |
| Stalled | Stalled agents and their neighbours | 0.4288 | 2.0× |
| Stall-gated queues | Single-file chains of more than four agents, at least half stalled | 0.6906 | 1.09× |

**Eight scenarios, 16 cases, consecutive unmoved ticks.** Escalating
prices gave the fewest settle ticks in the maze at 1,024 agents.
Radiating prices did best there at 256.

| Policy | Signal | Settle ticks |
|---|---|---:|
| Cooling | Nearby agents with cooling memory | 0.4119 |
| Escalating | Stall price rises by 1 every eight unmoved ticks up to the cap | 0.4220 |
| On-path | Escalating price fading along the remaining route | 0.4225 |
| Stalled + cooling | Stalled agents with cooling memory | 0.4280 |
| Stalled | Stalled agents and their neighbours | 0.4317 |
| Radiating | Escalating price with a widening footprint | 0.4349 |
| Stall-gated queues | Qualifying single-file chains and their approaches | 0.6753 |

**Experiment rejected — ungated queue detection.** In the screen it
disrupted flowing convoys and created adjacent single-file queues.

**Experiment rejected — planned-route demand.** It failed the safety
gate in 2 of 14 cells under scoped replanning; coupling prices to
planned routes also creates feedback between pricing and replanning.
Both remain selectable in the lab as rejected controls.

None of the nine combined-signal arms improved on its better
component in the 14-cell screen. A shared cap clipping the combined
signal is one plausible explanation; the experiment did not
instrument the cause.

## What pricing costs

Two costs scale with problem size rather than with crowding, and a
caller should size both before adopting any policy here.

**Applying prices.** Each repricing scans every tile and writes only
changed world costs. The lab also updates its price display array.
For a larger world, consider scanning just the union of the previous
and current signal footprints. Include tiles where heat is still
decaying.

Turning pricing on cost roughly a fifth of total run time on an
uncongested 1,024-agent run of the escalating-stall policy, and about
half at 256 agents. Read that as the price of the **whole mechanism**,
not of the sweep alone: it also contains the policy's own per-tick
bookkeeping, the replan selection, and the extra searching that
repricing provokes. The shares vary with policy and geometry.

**Selecting replans.** With constant-time queue and price lookups,
`request_replans_for_route_crossings` costs O(agents + inspected steps).
It skips ineligible and already queued agents and stops at the first
price increase on each route. In the worst case it visits every
eligible remaining step. Selection accounted for 89% of pricing samples
in one maze run at 1,024 agents.

Sparse price application addresses only the first of these.

## Choosing a planning budget

Scoping decides *which* agents replan; the planning budget decides *how
many* of them get served each tick. The two interact: pricing creates
replan demand, and the budget decides how fast that demand drains.

Every option below reads only simulation state, so replay stays exact.
A wall-clock budget is deliberately absent — it would read the host
clock, and identical inputs would then replan different agents on
different machines.

| Budget rule | Settle ticks | Elapsed time | Worst tick from tick 16 onward | Node expansions |
|---|---|---|---|---|
| Small fixed (4/tick) | 1.23 | 1.04 | **0.73** | 0.85 |
| Larger fixed (32/tick) | 0.74 | 1.51 | 2.23 | 1.91 |
| Scale with backlog | 0.78 | 1.41 | 2.09 | 1.72 |
| Drain the backlog | **0.67** | 2.37 | 10.34 | 4.06 |
| Fit a search-work target | 0.78 | 0.98 | 2.30 | 1.20 |

Ratios are against a fixed budget of 8 per tick, at 1,024 agents,
geometric means over the screened scenarios; lower is better. Every row
covers eight scenarios except *drain the backlog*, which covers seven:
it changes trajectories before the scripted walls land in one scenario,
so that scenario is not comparable for that rule and is excluded.

No rule wins on every column, so choose by your constraint: a small fixed
budget for late-tick latency, draining the backlog for offline throughput,
and a search-work target for general use. On the open-geometry cases, node
expansions stayed flat across all rules.

- **Lower late-tick latency.** Four requests per tick gave the lowest
  ratio of late maxima. It took 23% more ticks to settle. Individual
  searches vary in cost, so this cannot guarantee a frame deadline.
- **Fewest ticks to settlement.** Draining the backlog took 0.67× the
  settle ticks, 2.37× the elapsed time and 4.06× the search work.
  On the maze it expanded 1.82 billion nodes against 113 million for
  the default budget.
- **Search-work target.** This rule used about as many ticks as scaling
  with the backlog and less aggregate elapsed time.

**What this does not claim.** The elapsed-time column is the weakest
evidence in the table: five of the eight scenarios are individually
slower under the work-target rule even though its aggregate is ~1.0,
and the aggregate sits inside measurement drift. The settle-tick and
expansion columns matched across replays. Treat elapsed time as
indicative only. A search-work target is a *lagged* target, not a
bound: it sets this tick's request count from the previous tick's
average cost per search, so a single expensive search still overshoots
and the count reacts only afterwards. Its worst late tick ratio was
2.3×. A per-tick bound would require pausing or cancelling a search
mid-expansion, which the synchronous drain does not support.

The budget screen covered eight scenarios and two populations on one
platform.

## Route spreading composes with pricing

Set `PathAgentReplanOptions::equal_cost_tie_seed` to a nonzero value
when calling `process_weighted_path_agent_replans`. Each agent index
then gets a repeatable seed. This can spread walkers over equal-cost
routes even on open unit-cost floor. It cannot make a costlier route
competitive or guarantee balanced lanes. Zero keeps the canonical route.
Unit replans ignore the option.

Keep the seed and agent indices stable across replans. The planner ranks
lane coordinates consistently, so moving forward can preserve a lane.
The available lanes and turn order can still change. Retain a usable
route and replan when it becomes invalid or contention persists. Replanning
every step can add bends and repeat the search work.

Budget for extra probes on open floor and a full weighted search when
a direct attempt fails, even for a one-tile detour. On a 256-tile line
with one blocker, a seeded query retired about 13 times as many
instructions as the canonical shortcut. `max_requests` limits the number
of searches per call. Their individual costs can vary.

In a seven-scenario screen at 256 and 1,024 agents, spreading reduced
the aggregate settle-tick ratio for cooling, stalled plus cooling and
stall-gated queues. With spreading, queues stranded no extra agents in
all 14 cases, up from 13. The wider [population sweep][matrix] found
failures on the maze.
The screen predates seeded direct routes on unit terrain.

With spreading enabled, the lab can request a seeded wave after
topology has been idle and enough agents are waiting. A dominant
barrier with more than two separate openings suppresses the wave.
Once the first wave and the canonical queue drain, the lab checks
one qualifying snapshot. If blocked agents compete for at least 64
distinct next tiles, it requests a second wave with a different seed.
A topology revision or new journey leg resets these gates.

## Boundaries recorded with the evidence

- The supported nearby-agent recipe regressed the goal-wall geometry
  by a geometric mean of 1.49x across 64 populations. In the
  cooling-memory screen, the 256- and 1,024-agent ratios were 0.99x
  and 1.30x, for a geometric mean of about 1.13x. The experiments
  measured outcomes, not wall contention: if your map has no real
  contention, leave pricing off.
- On the fixpoint substrate, 17 of 132 marginal seeds changed
  terminal classification in both directions under pricing. Consumers
  requiring stable per-seed classification under that settle rule
  should leave pricing disabled.
- In the [two-platform sweep][matrix], all agents reached their goals
  with cooling, escalating stall and stalled plus cooling.
  Stall-gated queues with spreading were rejected. They stranded more
  agents than canonical routing on the maze at populations 752, 864,
  896, 912, 944 and 960.

[screens]: https://github.com/kindjie/tess/blob/main/docs/planning/evidence/exploratory/c5x-accounting/README.md
[matrix]: https://github.com/kindjie/tess/blob/main/docs/planning/evidence/exploratory/c5x-accounting/matrix/README.md

## Lab and example

- The [congestion lab](../../demo/congestion/)
  offers Off, nearby agents, eight other policies, two rejected
  controls and three period or price-cap variants. You can paint walls
  and watch the price overlay on the colony simulation.
- `examples/congestion_pricing.cc` is the compile-checked, copyable
  implementation of the full protocol — signal, publish, replan
  scoping, and restore — against installed headers only. Its replan
  scoping uses `tess::experimental::request_replans_for_route_crossings`,
  which is outside the 1.x stability promise.

[api-overlay-cost]: https://tess.owx.dev/api/structtess_1_1movement_1_1OverlayCost.html
[api-path-agent-state]: https://tess.owx.dev/api/structtess_1_1PathAgentState.html
[api-path-agent-routes]: https://tess.owx.dev/api/structtess_1_1PathAgentRoutes.html
[api-path-agent-replan-queue]: https://tess.owx.dev/api/classtess_1_1PathAgentReplanQueue.html
