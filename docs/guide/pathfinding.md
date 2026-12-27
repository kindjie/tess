---
title: C++ Grid Pathfinding Strategies for Game Workloads
description: >-
  Start with A*, then choose weighted routing, route caches, batches, or
  distance fields in the header-only tess C++20 grid pathfinding library.
---

# Pathfinding strategy

tess is a header-only C++20 grid pathfinding library for games, simulations,
and other headless spatial systems. It provides optimal unit-cost and weighted
A* over caller-owned tile data, plus reuse strategies for workloads with many
agents or repeated goals. It does not require an engine, renderer, or ECS.

!!! info "API used"

    [`tess::astar_path`][api-astar-path],
    [`tess::cached_astar_path`][api-cached-astar-path],
    [`tess::weighted_path_batch`][api-weighted-path-batch],
    [`tess::DistanceFieldProduct`][api-distance-field-product], and
    [`tess::FieldProductCache`][api-field-product-cache].

## Start with A*

[Install tess](../packaging.md), include `<tess/pathfinding.h>`, define a world
and passability field, then reuse one scratch object across queries:

<!-- tess-snippet: getting-astar source=examples/documentation.cc -->
```cpp
tess::PathScratch scratch;
const auto result = tess::astar_path<World, PassableTag>(
    world, tess::PathRequest{start, goal}, scratch);
```
<!-- /tess-snippet -->

Check `result.status` before using its cost or path. The returned
`tess::PathView` borrows the scratch storage and remains valid only until the
next query that reuses it. The [getting-started tutorial](../getting-started.md)
builds the complete world and field schema; the
[quickstart](https://github.com/kindjie/tess/blob/main/examples/quickstart.cc)
is a complete program.

## Choose a strategy

**The decision:** what shape is your path workload? Walk the spine in
order and stop at the first match. When unsure, start with plain
`astar_path` — every other branch is an optimization you adopt when a
measured workload justifies it.

1. **Do many agents share a goal set?** On a dense world, reuse a
   distance-field product with `FieldProductCache`. For a single shared
   goal on a sparse world, use `build_distance_field` or
   `build_weighted_distance_field`. Read paths from scratch while the
   world, residency and movement rules still match the build.
2. **Do weighted goals repeat in a batch?** `weighted_path_batch` can
   share a reverse field per goal. Eligible adjacent orthogonal searches
   use bounded buckets. Other models or excessive costs can use a heap.
   A goal that appears only once runs ordinary weighted A*, so a batch of
   all-distinct goals gains nothing from sharing. Other requests can also
   fall back.
3. **Do identical unit-cost routes repeat?** Keep one `UnitRouteCache`
   per world. Call `invalidate_if_world_changed` before the first
   `cached_astar_path` to capture the initial versions. After edits,
   publish content-version changes and check again before the next lookup.
4. **Otherwise** — `astar_path`, or `weighted_astar_path` with a
   movement class when passability or cost differs per unit.

## Branches

| Workload | API | Example |
| --- | --- | --- |
| Few one-off unit-cost queries | `astar_path` | `examples/queued_path.cc` |
| Per-unit rules or terrain costs | `MovementClass` + `weighted_astar_path` | `examples/web_traffic/traffic_model.cc` |
| Many agents, shared goal set (dense worlds only) | distance-field product + `FieldProductCache` | `examples/ant_farm_vertical.cc` |
| Weighted per-tick batches, repeated goals | `weighted_path_batch` | below |
| Repeated identical routes, unchanged map | `cached_astar_path` | `examples/documentation.cc` |

The [pathfinding note](../architecture/path.md) holds the normative
workload charts and semantics; this page only routes into them.

## Capabilities and boundaries

- **Routing rules:** plain A* handles unit-cost terrain;
  `weighted_astar_path` and movement classes add positive terrain costs and
  per-unit passability rules.
- **Workload reuse:** route caches serve repeated identical routes, batches
  amortize repeated weighted goals, and distance fields serve many starts that
  share a goal set.
- **World storage:** single-shot A*, route caches, and weighted batches support
  dense and sparse-resident worlds. Persistent distance-field products are
  dense-only. Scratch-backed fields also work on sparse worlds.
- **Scope:** tess plans grid routes. It is not a navigation-mesh generator or a
  continuous-space planner, and it does not compute globally optimal
  multi-agent plans. Joint movement and PIBT resolve contention when agents
  move instead.

The [interactive pathfinder](../../demo/) shows the basic A*
query, while the [colony demo](../../demo/colony/) exercises
retained routes and multi-agent movement. Reproducible timing and memory
evidence lives on the [performance page](../performance.md).
The [C++ grid pathfinding benchmark comparison](../pathfinding-strategy-comparison.md)
shows the four call shapes over one compiled, self-checking example.

## Thresholds

A single A* across an open 512x512 grid measures a couple of
microseconds, weighted or not — [performance](../performance.md) carries
the current figures and the conditions they were measured under. Plain
searches can remain cheap in absolute terms even when a repeated-route cache
or shared-goal batch has crossed over at a single-digit request count. Use the
[C++ grid pathfinding benchmark comparison](../pathfinding-strategy-comparison.md)
to identify the matching reuse shape, then measure the complete application
before adding retained state. The
[live colony demo](../../demo/colony/) makes the
difference tangible: toggle retained routes off and watch the per-tick
cost climb.

## What it looks like

<!-- tess-snippet: path-batch source=examples/documentation.cc -->
```cpp
tess::WeightedPathBatchScratch scratch;
const auto requests = std::array{
    tess::PathRequest{tess::Coord2{0, 0}, tess::Coord2{31, 31}},
    tess::PathRequest{tess::Coord2{0, 1}, tess::Coord2{31, 31}},
    tess::PathRequest{tess::Coord2{0, 2}, tess::Coord2{31, 31}},
};
const auto results =
    tess::weighted_path_batch<World, WeightedMovement, /*MaxCost=*/128>(
        world, requests, scratch);
```
<!-- /tess-snippet -->

<!-- tess-snippet: field-product source=examples/documentation.cc -->
```cpp
tess::GoalSet goals;
goals.add(tess::Coord2{31, 0});
goals.add(tess::Coord2{31, 31});

tess::DistanceFieldScratch scratch;
tess::DistanceFieldProduct product;
const auto built = tess::build_distance_field_product<World, PassableTag>(
    world, goals, product, scratch);

tess::FieldProductCache cache{1u << 20u};  // Byte-budgeted.
const auto stored = cache.store<World, PassableTag>(std::move(product));
const auto* shared = cache.lookup<World, PassableTag>(world, goals);
if (shared == nullptr) {
  return false;
}

const auto nearest = tess::nearest_target<World, PassableTag>(
    world, tess::Coord2{0, 31}, *shared, scratch);
```
<!-- /tess-snippet -->

## Learn and specify

- Teach: [getting-started §5](../getting-started.md), rung 5.
- Specify: [pathfinding note](../architecture/path.md) — request/result
  contracts, scratch reuse, cache invalidation, batch statistics.

## Horizon

!!! note "Congestion boundary"
    Flow and influence fields are designed but not shipped; see the
    [roadmap](../roadmap.md). tess does not ship a congestion field or
    a congestion-specific planner. Congestion-aware routing is instead
    a validated caller recipe over the shipped cost-field surface; the
    [congestion pricing guide](congestion.md) records its evidence and
    the screened alternatives.

    Each route is planned without looking at other agents, so a legal path
    does not mean the next step is free. Two movement tiers settle that when
    agents move. Joint movement admits a tick's moves together and prevents
    agents from stacking. On sparse worlds, restore occupancy after eviction
    under an agent (see [ECS](../architecture/ecs.md#sparse-residency)).
    By default (`SwapPolicy::Forbid`) a mutually blocked pair stays blocked
    rather than exchanging tiles. `Permit` and `PermitOnDeadlock` relax this.

    The dense-only PIBT tier also lets a blocked agent yield off its route,
    which can resolve a head-on when a legal yield exists. Match its ranking
    to movement passability. Progress depends on adaptive priorities and
    suitable topology. Try [Corridor right of way](../../demo/corridor/) with
    and without the passing pocket to see which moves each tier commits.
    Neither tier spreads agents across routes.

    Exact searches optimize individual routes under the supplied movement and
    cost rules. `ScopedFeasible` reuse and `PortalFirst` can return legal
    routes above the current optimum.
    At planning time, callers can price congested tiles or pass a nonzero
    `PathTieBreak` seed to `weighted_astar_path`. Different seeds can pick
    different optimal routes even on open unit-cost floor. Repeating a seed
    on the same inputs repeats the route. Zero keeps the canonical shortcuts.
    Seeded direct routes take extra probes, and a blocked line can require
    full A\* instead of a quick detour. Keep a usable route between replans.
    Reusing a seed helps preserve a lane, but frequent replans from new
    tiles can still add bends. For per-agent seeds, set
    `equal_cost_tie_seed` as described in
    [route spreading](congestion.md#route-spreading-composes-with-pricing)
    and [simulation](../architecture/simulation.md).

[api-astar-path]: https://tess.owx.dev/api/classtess_1_1PathScratch.html#a7b7d735ab95ab0db2275b679188873b4
[api-cached-astar-path]: https://tess.owx.dev/api/classtess_1_1PathScratch.html#aa95ff184a9767db00624e49b36b8d090
[api-weighted-path-batch]: https://tess.owx.dev/api/classtess_1_1DistanceFieldScratch.html#a2578c1d6fe0cee9d288168f7d9821811
[api-distance-field-product]: https://tess.owx.dev/api/classtess_1_1DistanceFieldProduct.html
[api-field-product-cache]: https://tess.owx.dev/api/classtess_1_1FieldProductCache.html
