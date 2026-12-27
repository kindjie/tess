---
description: >-
  Movement rules in tess: movement classes, passability terms, cost
  expressions, and pre-search reachability checks.
---

# Topology and precheck

**The decision:** is a failed search expensive enough, often enough, to
pay for region-graph upkeep? When unsure, skip the precheck until
profiling shows failed searches in the hot path.

## Branches

| Branch | Pick when |
| --- | --- |
| No precheck | goals are almost always reachable, so failures stay rare — a *successful* search is cheap (see [performance](../performance.md)), but a *failed* one floods the start's entire reachable component before reporting `NoPath`, which can cost orders of magnitude more |
| Precheck before searching | goals are frequently unreachable — doors, mining, multi-floor — or components are large enough that failure floods dominate the path budget |

The gate only ever prunes: the [pathfinding note](../architecture/path.md)
specifies the verdict semantics that make it safe to skip A* solely on
`Unreachable`.

## Rebuild cadence

| Cadence | Pick when |
| --- | --- |
| `Cadence::on_dirty(mask)` | edits are bursty. Run on matching pending notifications or an explicit request |
| Every N ticks | edits are continuous. Limit update frequency while the work per update varies |

`update_region_graph` can rebuild local topology for the supplied dirty
chunks and refresh shared graph structures. Incompatible graph state or
changed sparse residency can require a full rebuild.

Match the graph to the world state, movement class and transition
provider's identity and revision. A mismatch can return `GraphStale`.
Run the authoritative search yourself for every verdict except
`Unreachable`.

## What it looks like

<!-- tess-snippet: getting-topology source=examples/documentation.cc -->
```cpp
tess::LocalTopologyScratch scratch;
tess::RegionGraph graph;
tess::build_region_graph<World, Walker>(world, scratch, graph);

const auto verdict = tess::precheck_path<Walker>(
    graph, world, tess::PathRequest{start, goal}, precheck_scratch);
```
<!-- /tess-snippet -->

## Learn and specify

- Teach: [getting-started §6](../getting-started.md), rung 6;
  `examples/stairs_3d.cc` compares reachability with and without stairs,
  runs a precheck before demolition and verifies that the updated graph
  loses the connection.
- Specify: [topology note](../architecture/topology.md) — verdict
  semantics, incremental updates, transition providers.
