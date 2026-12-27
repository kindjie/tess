---
title: Getting Started with C++20 Grid Pathfinding
description: >-
  Install tess and build a typed grid world with A* pathfinding, topology
  checks, deterministic scheduling, and versioned render updates.
---

# Getting Started

This tutorial climbs the `tess` concept ladder in the order the pieces
compose: shapes, schemas, worlds, writes, pathfinding, topology, the
schedule loop, and the render bridge. Each stage links the maintained
architecture note and a runnable example. The `examples` preset builds
dependency-free native programs, including checks for shared browser
models. EnTT and Flecs examples need their integration options. Browser
artifacts use a separate build script. The
[home page](index.md#build-and-run-it) has a complete first program and
the commands that build and run it, and [Examples](examples.md) lists the
rest.

The pieces form one dirty-driven data flow. Callers own the queue, schedule,
agent storage, and presentation state; tess connects those objects without
owning an engine loop.

!!! info "API used"

    Worlds: [`tess::Shape`][api-shape],
    [`tess::FieldSchema`][api-field-schema], [`tess::World`][api-world].
    Composition: [`tess::OperationBatch`][api-operation-batch],
    [`tess::astar_path`][api-astar-path],
    [`tess::RegionGraphT`][api-region-graph],
    [`tess::Schedule`][api-schedule], and
    [`tess::DeltaFrame`][api-delta-frame].

```mermaid
flowchart TB
  accTitle: End-to-end simulation data flow
  accDescr: Queued edits record dirty metadata. Tasks notify the schedule, update topology and request replanning. The renderer consumes versioned invalidations.

  Caller["Game systems"] --> Queue["OperationBatch"]
  Queue --> Exec["Plan and execute"]
  Exec --> World["World fields"]
  Exec --> Dirty["Dirty masks, bounds, and content versions"]
  Exec -->|"Notify schedule"| Topology["OnDirty topology task"]
  Dirty -->|"Collect chunks"| Topology
  Topology -->|"Request replans"| Paths["Path-agent replanning"]
  Paths --> Move["Validate and commit movement"]
  Move --> World
  Move -->|"Mark edits"| Dirty
  Dirty --> Collector["DeltaCollector"]
  Collector --> Frame["Versioned DeltaFrame"]
  Frame --> Renderer["Consumer-owned presentation state"]
```

Consume the library per the [installation guide](packaging.md). CMake users can
use an installed package, `FetchContent`, or `add_subdirectory` and link
`tess::tess`; compiler-only consumers can extract the portable headers asset
and add its `include` directory. Then include the pathfinding facade:

<!-- tess-snippet: getting-pathfinding-include source=examples/documentation.cc -->
```cpp
#include <tess/pathfinding.h>
```
<!-- /tess-snippet -->

## 1. Shape: the compile-time world model

A `tess::Shape` fixes the world and chunk dimensions at compile time.
Chunk dimensions must be powers of two that evenly divide the world
dimensions; both are `tess::Extent3` values.

<!-- tess-snippet: getting-shape source=examples/documentation.cc -->
```cpp
using Shape = tess::Shape<tess::Extent3{32, 32}, tess::Extent3{8, 8}>;
```
<!-- /tess-snippet -->

One model covers 2D (`z` defaults to `1`), vertical cross-sections (`y = 1`),
and full 3D. An axis of extent one adds no tile layers. Tess still uses
signed `tess::Coord3` coordinates. Top-down APIs also accept a
`tess::Coord2` and lift it to the `z = 0` plane.

- Architecture: [`architecture/shape.md`](architecture/shape.md)
- Example: `examples/ant_farm_vertical.cc` (a degenerate-axis x-z world)

## 2. FieldSchema: what each tile stores

Each field in a `tess::FieldSchema` has a unique tag type. Its value must
satisfy `TileFieldValue` — an unqualified object type with nonthrowing
default construction, trivial copying, trivial copy assignment and trivial
destruction. Store an ID or handle for more complex state.

<!-- tess-snippet: getting-schema source=examples/documentation.cc -->
```cpp
struct PassableTag {};
struct CostTag {};
struct ConstructionTag {};

using Schema = tess::FieldSchema<tess::Field<PassableTag, std::uint8_t>,
                                 tess::Field<CostTag, std::uint32_t>,
                                 tess::Field<ConstructionTag, std::uint8_t>>;
```
<!-- /tess-snippet -->

Storage is struct-of-arrays per chunk: each field is a contiguous span
per chunk page, which is what the block kernels and path queries iterate.

- Architecture: [`architecture/storage.md`](architecture/storage.md)

## 3. World: residency policies

A world binds a shape and schema to a residency policy:

<!-- tess-snippet: getting-world source=examples/documentation.cc -->
```cpp
using World = tess::AlwaysResidentWorld<Shape, Schema>;
using WeightedMovement =
    tess::movement::PositiveCostFieldMovement<PassableTag, CostTag>;
```
<!-- /tess-snippet -->

`AlwaysResidentWorld` keeps every chunk allocated - the simplest choice and the
right default for small or dense worlds. `SparseResidentWorld` (see
`tess/storage/sparse_world.h`) materializes chunks on demand within a fixed
memory budget for large or mostly empty worlds. Queued operations (rung 4),
PIBT movement, and distance-field and route products compile only against
`AlwaysResidentWorld`; the [residency
guide](guide/residency.md#dense-only-subsystems) lists every dense-only
subsystem. Construct the world inside the application lifecycle so allocation
failures can be reported at its error boundary. The `WeightedMovement` alias
above uses `PositiveCostFieldMovement`. Fields start zeroed, so a fresh world
is fully impassable. Before pathing, set a truthy passability flag and a
positive cost on each traversable tile.

- Architecture: [`architecture/storage.md`](architecture/storage.md)
- Example: `examples/sparse_stream.cc` (budget-bounded residency and the
  `Indeterminate` stream-and-retry flow)

## 4. Writing tiles: direct access vs queued operations

For setup, write fields directly:

<!-- tess-snippet: getting-direct-write source=examples/documentation.cc -->
```cpp
world.field<PassableTag>(tess::Coord2{4, 2}) = 1;
```
<!-- /tess-snippet -->

For bulk setup in a dense world, `world.fill_field<PassableTag>(1)` assigns
one value to every tile. Like direct `field()` writes, it does not implicitly
mark chunks dirty or advance their content versions. For simulation-time
edits on dense worlds, use queued operations. A
`tess::OperationBatch` collects declared edits (domain, touched fields, dirty
mask, write policy), `tess::plan_operations` validates them into a
conflict-checked plan, and `tess::execute_plan` runs the writes through
chunk views. The write policy (for example `WritePolicy::UniquePerChunk`)
determines which writes can run in parallel. Execution records the declared
dirty bits. To wake scheduled consumers, use `AutoExecTask`, return the
bits from your task or call `Schedule::notify_dirty` between runs.
Update affected topology before using the graph. Call `mark_pathing_dirty`
if an edit can invalidate retained path-agent routes. See the
[writes guide](guide/writes.md) for direct writes and sparse worlds.

After each batch, drain completed results once on the owning thread in
enqueue order. Clear the result channel (`tess/ops/result_channel.h`)
alongside the operation batch before reusing handles. `AutoExecTask`
manages its own channel.

- Architecture:
  [`architecture/queued-operations.md`](architecture/queued-operations.md)
- Example: `examples/queued_path.cc` (the smallest end-to-end queued edit
  plus A* query)

## 5. Pathfinding: A*, movement classes, weighted routing

The basic query needs only a passability field and reusable scratch:

<!-- tess-snippet: getting-astar source=examples/documentation.cc -->
```cpp
tess::PathScratch scratch;
const auto result = tess::astar_path<World, PassableTag>(
    world, tess::PathRequest{start, goal}, scratch);
```
<!-- /tess-snippet -->

Check `result.status == tess::PathStatus::Found`; `result.cost` is the
step count and `result.path` is a `tess::PathView` - a non-owning span
of `Coord3` that borrows `scratch` and is invalidated by the next query
that reuses it.

Richer rules live in movement classes, which combine passability
predicates and cost sources over schema fields:

<!-- tess-snippet: getting-movement-class source=examples/documentation.cc -->
```cpp
using Walker = tess::movement::MovementClass<
    tess::movement::AllOf<
        tess::movement::Field<PassableTag>,
        tess::movement::Not<tess::movement::Field<ConstructionTag>>>,
    tess::movement::FieldCost<CostTag>>;
```
<!-- /tess-snippet -->

`tess::weighted_astar_path` reads cost fields. On dense worlds, agents sharing
goals can reuse a distance-field product. For a single goal on a sparse world,
use a scratch-backed field. `tess::weighted_path_batch` can share work across
repeated goals; a goal that appears once runs ordinary weighted A*. For
repeated unit-cost queries on an unchanged map, use `tess::cached_astar_path`.
The [pathfinding note](architecture/path.md) maps each workload shape to its
API.

- Architecture: [`architecture/path.md`](architecture/path.md)
- Example: `examples/path_agents.cc` (a multi-agent tick loop with
  replanning)

## 6. Topology: the region graph and the precheck

A per-movement-class region graph summarizes connectivity so that
definitively unreachable queries are rejected without expanding the
grid:

<!-- tess-snippet: getting-topology source=examples/documentation.cc -->
```cpp
tess::LocalTopologyScratch scratch;
tess::RegionGraph graph;
tess::build_region_graph<World, Walker>(world, scratch, graph);

const auto verdict = tess::precheck_path<Walker>(
    graph, world, tess::PathRequest{start, goal}, precheck_scratch);
```
<!-- /tess-snippet -->

The graph must match the world state, movement rules and transition
provider's identity and revision. A mismatch can return `GraphStale`.
Only `PrecheckStatus::Unreachable` proves failure. For every other verdict,
run the path query yourself.

`tess::update_region_graph` can rebuild local topology for the supplied
dirty chunks and refresh shared graph structures. Incompatible graph state
or changed sparse residency can force a full rebuild. Providers such as
`tess::StairTransitions` extend a class's connectivity across z-levels.

- Architecture: [`architecture/topology.md`](architecture/topology.md)
- Example: `examples/stairs_3d.cc` (graph reachability with and without
  stairs, a precheck before demolition and a graph update afterwards)

## 7. The Schedule: composing a frame

The scheduling and render layers use the broader simulation facade:

<!-- tess-snippet: getting-simulation-include source=examples/documentation.cc -->
```cpp
#include <tess/simulation.h>
```
<!-- /tess-snippet -->

`tess::Schedule` runs tasks in fixed phases (`Input`, `PreUpdate`, ...,
`Movement`, `Commit`, `Topology`, ...). Tasks can run every tick or every
N ticks. `Cadence::on_dirty(mask)` runs when matching notifications are
pending or a run is explicitly requested.
`tess::AutoExecTask` wraps the queued-operation pipeline (plan, execute,
ack results) as a schedule task, and `tess::run_schedule_frame` drives
the whole thing under a fixed-step clock:

<!-- tess-snippet: getting-schedule source=examples/documentation.cc -->
```cpp
tess::Schedule schedule;
schedule.add_task(
    {"build", tess::SimPhase::PreUpdate, tess::Cadence::every_tick()},
    build_task);
schedule.add_task({"topology", tess::SimPhase::Topology,
                   tess::Cadence::on_dirty(kTerrainDirty)},
                  topology_task);
schedule.seal();

tess::SimClock clock;
tess::FixedStepAccumulator accumulator(20, 8);
tess::run_schedule_frame(schedule, clock, accumulator, 1.0 / 20.0,
                         tess::SimTimeControl{tess::SimSpeed::Speed1x});
```
<!-- /tess-snippet -->

Schedule tasks themselves run serially; the selectable parallel phase
executor (see `tess/ops/phase_executor.h`) parallelizes the planned,
write-policy-compatible queued operations a task submits. The worker pool
is the production parallel backend; the scoped-thread executor is an
address-stable per-dispatch alternative. Whether the pool pays off depends on
how much work each chunk does — see
[performance](performance.md#when-the-worker-pool-is-worth-it), which
publishes measured four-worker figures and the crossover below which the
pool loses. Declaring an honest `WritePolicy` on each operation is what
licenses parallel execution, with no changes to operation code.

- Architecture: [`architecture/simulation.md`](architecture/simulation.md)
- Example: `examples/colony_2d.cc` (the flagship composition: queued
  construction, OnDirty topology rebuild, movement-class agents, and
  render deltas in one loop)

## 8. The render bridge: versioned DeltaFrames

A `tess::DeltaCollector` publishes versioned `DeltaFrame` records. They
identify tiles or regions to refresh. Read the values from the world
or supply them through your own channel.

<!-- tess-snippet: getting-render-deltas source=examples/documentation.cc -->
```cpp
tess::collect_tile_deltas(deltas, world, kTerrainDirty);
const auto frame = deltas.publish();
```
<!-- /tess-snippet -->

Start with a baseline. Reserve one chunk record per dense chunk or
resident sparse chunk. Check `delta_frame_applicable` before applying
each frame. After a gap or truncation, request a new baseline and
resnapshot entities. Handle sparse residency changes explicitly. See
the [presentation guide](guide/presentation.md).

The frame borrows collector storage: its spans are valid until the next
`publish()` or `reserve()`, or until the collector is moved or destroyed,
so apply it or copy what you need before publishing again. After that,
the record accessors (`chunks()`, `tiles()`, `entities()`, `overlays()`,
`overlay_nodes()`) and `empty()` abort the process. The `header` is a value
member and stays readable for as long as the frame object exists. Tess
performs no generation check on a span already extracted from the frame.

- Architecture: [`architecture/simulation.md`](architecture/simulation.md)
- Archived design:
  [render delta presentation bridge TDD][render-tdd]
- Example: `examples/render_delta_consumer.cc` (a standalone consumer
  rebuilding a shadow grid)

[render-tdd]: https://github.com/kindjie/tess/blob/main/docs/tdd/render-delta-presentation-bridge.md
[api-shape]: https://tess.owx.dev/api/structtess_1_1Shape.html
[api-field-schema]: https://tess.owx.dev/api/structtess_1_1FieldSchema.html
[api-world]: https://tess.owx.dev/api/classtess_1_1World.html
[api-operation-batch]: https://tess.owx.dev/api/classtess_1_1OperationBatch.html
[api-astar-path]: https://tess.owx.dev/api/classtess_1_1PathScratch.html#a7b7d735ab95ab0db2275b679188873b4
[api-region-graph]: https://tess.owx.dev/api/classtess_1_1RegionGraphT.html
[api-schedule]: https://tess.owx.dev/api/classtess_1_1Schedule.html
[api-delta-frame]: https://tess.owx.dev/api/classtess_1_1DeltaFrame.html

## Where next

- The [decision guide](guide/README.md) — once the concepts are
  familiar and you need to choose between residency policies, write
  paths, and path strategies for a real workload.
- ECS integration by concepts, with independently gated EnTT and Flecs
  adapters and a deliberately custom micro-ECS example:
  [`architecture/ecs.md`](architecture/ecs.md),
  `examples/custom_ecs_min.cc`, `examples/entt_pawns.cc`,
  `examples/flecs_pawns.cc`.
- Compile-gated diagnostics, tracing, and the ImGui panels:
  [`architecture/diagnostics.md`](architecture/diagnostics.md).
- Benchmarks, thresholds, and the trend snapshot:
  [`performance.md`](performance.md).
