---
title: Tutorials and Learning Paths
description: >-
  Follow tess learning paths for basic pathfinding, flow field steering,
  colony simulation, strategy selection, and congestion-aware movement.
---

# Tutorials

Start with the existing [getting-started tutorial](getting-started.md), then
use the [live pathfinder](../demo/) to change endpoints and obstacles while
the same core query runs in WebAssembly. Together they are the basic
pathfinding learning path; this page does not introduce a competing beginner
sequence.

## Flow field steering

The [flow field steering tutorial](tutorial/flow-steering.md) builds one
dense distance product for a shared goal, then moves independent agents by
reading public distance labels rather than retained directions. Its compiled
native model and embedded WebAssembly view demonstrate deterministic next-step
selection, goal rebuilds, and explicit at-goal and unreachable states.

Use this path after basic pathfinding when many independent agents share a
destination and retaining complete paths would duplicate guidance.

## Colony simulation

The [colony composition tutorial](tutorial/colony-composition.md) follows
queued wall edits through topology, planning and movement in each fixed
tick. The model publishes a `DeltaFrame` once per host frame.

1. [`path_agents.cc`][path_agents] shows goal assignment, retained unit-cost
   routes, a movement-step limit and full replanning after a terrain edit.
2. [`colony_2d.cc`][colony] schedules topology updates after movement and
   requests full replanning for the next agent tick.
3. The [live colony](../demo/colony/) and its native check share a separate
   [`web_colony` model][web_colony]. It refreshes topology in Pathing before
   Movement, budgets planning requests and handles blocked agents. The
   browser interpolates positions for display.

Use this family when you want to understand the boundary between simulation
state, retained paths, and presentation state.

## Colony diagnostics

The [colony diagnostics tutorial](guide/diagnostics.md) compiles that same
model in a separately gated host. It captures real path, queued-phase, timing,
allocation, and lifecycle-flow snapshots on the recording thread, then hands
read-only values to Dear ImGui and accessible DOM status.

Use it after the colony composition tutorial when you need to distinguish
instrumentation counters from lifecycle conservation and from pathfinding
flow fields.

## Procedural sparse streaming

The [procedural sparse-stream tutorial](tutorial/procedural-sparse-stream.md)
holds a large bounded world to 32 resident pages. Its shared native and Wasm
model demonstrates deterministic chunk generation, an ordered 5×5 camera
window update, LRU eviction, and agents that retry indeterminate routes.

Use it after basic pathfinding and the residency guide when a complete dense
world would exceed the available memory budget.

## Pathfinding strategies

The strategy family connects API call shape to measured workload shape:

1. [`pathfinding_strategies_model.cc`][strategies] runs plain A*, exact route
   caching, weighted batches, and shared-goal distance fields on one map.
2. The [interactive comparison](../demo/strategies/) exposes the paths and
   reuse counters without treating browser timing as a benchmark.
3. The [strategy comparison article](pathfinding-strategy-comparison.md)
   explains the decision boundary and links to the benchmark evidence.

Use the [pathfinding decision guide](guide/pathfinding.md) for a compact
branch-by-branch choice after working through the comparison.

## Congestion pricing

The congestion family keeps the supported recipe, evidence, and experimental
lab visibly separate:

1. [`congestion_pricing.cc`][congestion_recipe] is the focused public-API
   recipe for a separate surcharge field and affected-route replanning.
2. The [`web_congestion` model][web_congestion] layers screened policies over
   the colony model. Its native runner checks wall admission and reports
   simulation outcomes separately.
3. The [congestion pricing guide](guide/congestion.md) states which results
   are supported, rejected, or experimental.
4. [Congestion Lab](../demo/congestion/) makes those variants explorable.

Congestion pricing changes route cost. Reservations, collision avoidance,
and local steering remain separate coordination concerns.

## Advanced labs and integrations

These experiences are useful next steps, but do not need dedicated tutorials
yet:

- [Congestion Lab](../demo/congestion/) compares pricing policies.
- [Traffic Lab](../demo/traffic/) shows a large deterministic crowd workload.
- [Tower](../demo/tower/) explores one routed three-dimensional world.
- [WebGPU](../demo/webgpu/) demonstrates the optional GPU transport boundary,
  not GPU pathfinding.

The [examples catalog](examples.md) groups every compiled model, lab, recipe,
and optional integration by how it is best used.

[path_agents]: https://github.com/kindjie/tess/blob/main/examples/path_agents.cc
[colony]: https://github.com/kindjie/tess/blob/main/examples/colony_2d.cc
[web_colony]: https://github.com/kindjie/tess/tree/main/examples/web_colony
[strategies]: https://github.com/kindjie/tess/blob/main/examples/pathfinding_strategies_model.cc
[congestion_recipe]: https://github.com/kindjie/tess/blob/main/examples/congestion_pricing.cc
[web_congestion]: https://github.com/kindjie/tess/tree/main/examples/web_congestion
