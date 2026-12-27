---
description: >-
  Writing tile data in tess: direct field writes versus queued
  operations, versioned edits, and replan notification.
---

# Writes

**The decision:** does anything downstream need to react to the edit?
For dense worlds, queue simulation edits with a nonempty dirty mask
describing the work to do. Execution records those bits. Direct writes
need explicit marking with `mark_dirty` or, when topology freshness
must change, `mark_topology_dirty`.

To wake scheduled consumers, use `AutoExecTask`, return dirty bits from
your task or call `Schedule::notify_dirty` from the frame owner between
runs. Refresh affected topology before using the graph. If the edit can
invalidate retained routes, call `mark_pathing_dirty` on the path-agent
tick state.

Queued operations require an `AlwaysResidentWorld`. A
`SparseResidentWorld` edits during simulation with direct writes instead; see
[Sparse worlds](#sparse-worlds) below, and the
[residency guide](residency.md#dense-only-subsystems) for the other
dense-only subsystems.

## Branches

| Branch | Pick when | You commit to |
| --- | --- | --- |
| Direct field writes (dense) | setup, loading, tests, tools — nothing consumes dirty state | keeping these writes out of the simulation loop |
| Queued operations (dense) | simulation edits that need dirty tracking or parallel execution | declaring a domain, touched fields, dirty mask, and `WritePolicy` per operation |
| Direct writes with explicit marking (sparse) | any edit to a `SparseResidentWorld`, including during simulation | materializing the chunk, marking the edit, and reporting its dirty bits to the schedule yourself |

The declared `WritePolicy` is what licenses parallel execution later —
declare it honestly even while running serial. Completion reporting
(result channels) is part of the same contract; the
[queued-operations note](../architecture/queued-operations.md) specifies
both.

## What it looks like

<!-- tess-snippet: getting-direct-write source=examples/documentation.cc -->
```cpp
world.field<PassableTag>(tess::Coord2{4, 2}) = 1;
```
<!-- /tess-snippet -->

## Sparse worlds

`field()` requires a resident chunk. `ensure_resident` marks an existing
page most recently used. Only materializing a missing chunk at capacity
evicts the least recently used page. Write the field and mark the edit with
`mark_topology_dirty` (passability) or `mark_dirty` (other consumers).

<!-- tess-snippet: sparse-edit-task source=examples/sparse_stream.cc -->
```cpp
const auto wall = tess::Coord3{40, 0, 0};
const auto key =
    tess::chunk_key<StreamShape>(tess::chunk_coord<StreamShape>(wall));
(void)world->ensure_resident(key);  // field() requires a resident chunk.
world->field<PassableTag>(wall) = 0;
world->mark_topology_dirty(key, kTerrainDirty,
                           tess::Box3{wall, tess::Extent3{1, 1, 1}});
*edited = key;
// World dirty bits do not wake the schedule; the task result does.
return {.dirty_mask = kTerrainDirty};
```
<!-- /tess-snippet -->

A sparse world's region graph is a `SparseRegionGraph`, frozen to the
resident set it was built from. Update it with the edited chunks from the
`OnDirty` task:

<!-- tess-snippet: sparse-edit-topology source=examples/sparse_stream.cc -->
```cpp
tess::LocalTopologyScratch scratch;
const tess::ChunkKey dirty[] = {*edited};
const auto result = tess::update_region_graph<StreamWorld, PassableTag>(
    *world, scratch, *graph, dirty);
```
<!-- /tess-snippet -->

Materializing or evicting a chunk also stales the graph, without setting any
dirty bit. Call `update_region_graph` after residency changes too; it detects
them and rebuilds from the current resident set:

<!-- tess-snippet: sparse-residency-change source=examples/sparse_stream.cc -->
```cpp
// A residency change also stales the graph. update_region_graph detects it
// and rebuilds from the resident set, so call it after streaming too.
(void)world.evict(tess::ChunkKey{2});
const auto stale = !tess::is_region_graph_fresh(world, graph);
(void)tess::update_region_graph<StreamWorld, PassableTag>(world, scratch,
                                                          graph, {});
```
<!-- /tess-snippet -->

`examples/sparse_stream.cc` runs these steps inside a schedule and checks
that the precheck sees the new wall.

## Learn and specify

- Run [`parallel_edits.cc`](../examples.md#focused-c-recipes) to compare
  the same chunk edits with serial and worker pool execution.
- Teach: [getting-started §4](../getting-started.md), rung 4;
  `examples/queued_path.cc` is the smallest queued edit,
  `examples/colony_2d.cc` the schedule-integrated form.
- Specify: [queued-operations note](../architecture/queued-operations.md)
  (planning, write policies, result channels).
