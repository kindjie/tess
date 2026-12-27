---
description: >-
  Choosing tess world storage: always-resident versus sparse residency
  under a fixed memory budget, and what each supports.
---

# Residency

**The decision:** can every chunk of the world stay allocated within your
memory budget? When unsure, pick `AlwaysResidentWorld`, but decide early
if the world may outgrow it. Moving to a sparse world later is not a type
change alone: construction takes a `ResidencyConfig`, code must materialize
chunks before writing them and cope with eviction and missing-chunk results,
and several subsystems compile only against a dense world (listed under
[Dense-only subsystems](#dense-only-subsystems)).

## Branches

| Branch | Pick when | You commit to |
| --- | --- | --- |
| `AlwaysResidentWorld` | full storage fits the budget and most chunks are actually used | nothing extra: residency is a no-op, every query is answerable |
| `SparseResidentWorld` | full storage exceeds the budget, or occupancy is a small fraction of the shape | a `ResidencyConfig` byte budget, explicit residency management, LRU eviction, handling `PathStatus::Indeterminate` via a `MissingChunkPolicy`, direct writes with explicit dirty marking instead of queued operations, and giving up every [dense-only subsystem](#dense-only-subsystems) |

## Dense-only subsystems

These entry points `static_assert` an `AlwaysResidentWorld`, so a sparse
world fails to compile at the call rather than at run time:

- **Queued operations:** `plan_operations`, `PlannedOperation::create`,
  `execute_planned_operation`, and `merge_planned_dirty`
  (`tess/ops/queued.h`), and
  `AutoExecTask` (`tess/sim/auto_exec.h`), which plans when it runs. An
  `OperationBatch` itself is world-independent, but nothing can plan it
  against a sparse world. On a sparse world, write fields directly and
  record the edit as the [writes guide](writes.md#sparse-worlds) shows.
- **PIBT movement:** `advance_path_agents_with_pibt`
  (`tess/sim/pibt_movement.h`). Use another movement tier.
- **Distance-field products:** `build_distance_field_product`,
  `build_weighted_distance_field_product`, `distance_field_product_path`,
  `weighted_distance_field_product_path`, and `nearest_target`
  (`tess/path/field_product_cache.h`). Fields built into scratch with
  `build_distance_field` and `build_weighted_distance_field` do support
  sparse worlds.
- **Route products:** `build_weighted_route_product`,
  `build_weighted_portal_route_product`, and
  `build_weighted_chunk_portal_route_product` (and its `_cached` form).
  Call `weighted_astar_path` directly on a sparse world.

The path runtime compiles on both world types, but its product-backed
options (`use_unit_field_product_cache`,
`use_weighted_field_product_cache`, and
`WeightedReplanStrategy::PortalFirst`) and the unit route cache's
`UnitRouteStaleness::ScopedFeasible` mode take effect only on a dense
world. A sparse world ignores them: requests take the runtime's exact,
non-product path, and the route cache keeps whole-world invalidation.

Block iteration (`tess/block/block.h`) also compiles on both. A chunk
domain is a snapshot of keys, and on a sparse world every key in it must
still be resident when it is iterated: a key that is not stops the process
with a diagnostic in every build. Evicting a chunk, including through an
`ensure_resident` call that triggers LRU eviction, expires every domain
that names it, so build the domain after residency changes and iterate it
before the next.

The same rule covers direct access. On a sparse world `chunk`, `meta`,
`field`, `field_span`, the dirty and active mask readers, and the per-key
`mark_*` and `clear_*` calls require a resident chunk and stop the process
with a diagnostic, in every build, when it is not. A key or coordinate kept
across an `ensure_resident` or `evict` call may have lost its chunk: ask
with `is_resident`, `resident_ref`, or a `try_` accessor before using it.
The ECS lifecycle intents do this for an agent's stored tile, so despawning,
parking, or teleporting an agent whose chunk was evicted succeeds (see the
[ECS note](../architecture/ecs.md#sparse-residency)).

## Thresholds

The Tess-owned inline page-storage cost is a compile-time constant — print or
`static_assert` `World::storage_byte_size` before deciding. It excludes any
dynamic storage or referenced objects managed by field values. For the sparse
branch, the `ResidencyConfig` byte budget is a page-storage budget: it is
converted to a capacity in whole pages of `page_byte_size`, with a minimum of
one page even when the budget is smaller than a page and a maximum of the
world's chunk count. Residency bookkeeping and storage managed by field
values are outside it. Size the budget from the number of *simultaneously
hot* chunks, not the world size, or the LRU will thrash.

## What it looks like

<!-- tess-snippet: storage-dense-world source=examples/documentation.cc -->
```cpp
tess::AlwaysResidentWorld<MyShape, MySchema> dense_world;
auto pages = dense_world.chunks();
auto& page = dense_world.chunk(tess::ChunkKey{3});
auto resolved = dense_world.resolve(tess::Coord3{10, 20, 0});
dense_world.field<TerrainTag>(tess::Coord3{10, 20, 0}) = 7;
auto terrain = dense_world.field_span<TerrainTag>(tess::ChunkKey{3});
```
<!-- /tess-snippet -->

<!-- tess-snippet: sparse-budget source=examples/sparse_stream.cc -->
```cpp
constexpr auto budget = 16 * HugeSparse::page_byte_size;
HugeSparse world{tess::ResidencyConfig{budget}};  // Materializes no chunks.

for (std::uint64_t key = 0; key < 64; ++key) {
  (void)world.ensure_resident(tess::ChunkKey{key});  // LRU-evicts at cap.
}

static_assert(HugeDense::storage_byte_size == 64 * budget);
const auto ok = world.resident_byte_size() <= world.byte_budget();
```
<!-- /tess-snippet -->

<!-- tess-snippet: sparse-indeterminate source=examples/sparse_stream.cc -->
```cpp
tess::PathScratch scratch;
const auto pending = tess::astar_path<StreamWorld, PassableTag>(
    world, request, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
// pending.status == PathStatus::Indeterminate: a non-resident chunk was
// skipped, so failure is not proven -- materialize the chunk and retry.

(void)world.ensure_resident(tess::ChunkKey{1});
open_row(world, 32, 63);
const auto found = tess::astar_path<StreamWorld, PassableTag>(
    world, request, scratch, tess::MissingChunkPolicy::ReportIndeterminate);
```
<!-- /tess-snippet -->

## Learn and specify

- Run [`sparse_save_restore.cc`](../examples.md#focused-c-recipes) to see
  which chunks survive a save and which need the application backing store.
- Teach: [getting-started §3](../getting-started.md), rung 3.
- Specify: [storage note](../architecture/storage.md) (residency and
  eviction), [pathfinding note](../architecture/path.md) (sparse
  coverage semantics).

## Scope

Sparse worlds materialize chunks on demand under the byte budget. Tess archives
the current resident set; applications own durable backing storage and decide
when and from where non-resident chunk data is supplied.
