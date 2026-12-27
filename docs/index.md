---
title: C++20 Grid Pathfinding and Simulation Library
description: >-
  tess is a header-only C++20 library for grid pathfinding, tile-world
  storage, and deterministic simulation in games and headless systems.
---

<div class="tess-hero" markdown>

![tess](assets/tess-logo.svg#only-light){ width="520" }
![tess](assets/tess-logo-dark.svg#only-dark){ width="520" }

# C++20 grid pathfinding and simulation, without an engine

`tess` is a header-only C++20 library for bounded grid storage,
topology-aware pathfinding, and deterministic simulation updates. It supplies
the spatial substrate while leaving rendering, physics, and entity ownership
to your application. Determinism here means that queued-operation results
match for identical inputs, serially or on any worker count, when the
operation kernels are deterministic and operation-local; the
[integration policy](integration-policy.md#determinism-across-thread-counts)
gives its scope.

This site documents the unreleased `v1.3.0` development API. The latest
release is `v1.2.1`. The 1.x release line preserves the documented stable
source API. See [support and compatibility](support.md)
for the stability policy and the [roadmap](roadmap.md) for future work.
{ .tess-version }

[Get started](getting-started.md){ .md-button .md-button--primary }
[Explore tutorials](tutorials.md){ .md-button }
[API reference](api/){ .md-button }

</div>

## Live demonstrations

<div class="grid cards tess-demo-cards" markdown>

- :material-map-marker-path:{ .lg .middle } __Live pathfinder__

    ---

    Move endpoints, paint obstacles, and inspect a real A* query compiled from
    the C++20 library.

    [:octicons-arrow-right-24: Open pathfinder](demo/)

- :material-routes:{ .lg .middle } __Strategy comparison__

    ---

    Compare A*, route caching, weighted batches, and shared-goal fields by
    their call shape and reuse counters.

    [:octicons-arrow-right-24: Compare strategies](demo/strategies/)

- :material-city:{ .lg .middle } __Colony simulation__

    ---

    Watch up to 1,024 agents replan around queued wall edits in a deterministic
    fixed-step model.

    [:octicons-arrow-right-24: Run colony](demo/colony/)

- :material-chart-timeline-variant:{ .lg .middle } __Live diagnostics__

    ---

    Inspect path, queued-phase, trace, timing, and consumer allocation
    snapshots through Dear ImGui and mirrored HTML controls.

    [:octicons-arrow-right-24: Inspect diagnostics](demo/diagnostics/)

- :material-transit-connection-variant:{ .lg .middle } __Congestion Lab__

    ---

    Explore supported, rejected, and experimental congestion-pricing variants
    over the colony workload.

    [:octicons-arrow-right-24: Open Congestion Lab](demo/congestion/)

- :material-highway:{ .lg .middle } __Traffic Lab__

    ---

    Run a large deterministic crowd model with explicit planning budgets and
    separately reported browser presentation costs.

    [:octicons-arrow-right-24: Open Traffic Lab](demo/traffic/)

- :material-tower-fire:{ .lg .middle } __Tower__

    ---

    Route through one six-floor world whose stair transitions connect the
    vertical topology.

    [:octicons-arrow-right-24: Climb the tower](demo/tower/)

- :material-expansion-card-variant:{ .lg .middle } __WebGPU integration__

    ---

    Exercise the optional GPU transport and submission boundary; pathfinding
    itself remains on the CPU.

    [:octicons-arrow-right-24: Inspect WebGPU](demo/webgpu/)

</div>

## A complete path query

A complete program with a world shape, a field schema, and an A* query. It is
`examples/quickstart.cc`, compiled and run in CI; save it as `main.cc` to build
it yourself:

<!-- tess-snippet: readme-astar source=examples/quickstart.cc -->
```cpp
#include <tess/core/config.h>
#include <tess/io.h>
#include <tess/pathfinding.h>

#include <cstdint>
#include <exception>
#include <iostream>

// 1. Define a 4x4 2D grid and the data stored for each tile.
struct PassableTag {};
using Shape = tess::Shape<tess::Extent3{4, 4}, tess::Extent3{4, 4}>;
using Schema = tess::FieldSchema<tess::Field<PassableTag, std::uint8_t>>;
using World = tess::AlwaysResidentWorld<Shape, Schema>;

auto run_example() -> int {
  // 2. Create the world and mark the tiles that can be crossed.
  World world;  // Zero-initialized: every tile starts impassable.
  world.fill_field<PassableTag>(1);  // All tiles passable for this example.

  // 3. Reuse this scratch storage for repeated path queries.
  tess::PathScratch scratch;
  const auto result = tess::astar_path<World, PassableTag>(
      world, tess::PathRequest{tess::Coord2{0, 0}, tess::Coord2{2, 1}},
      scratch);

  // 4. Check the status, then print the path coordinates and total cost.
  if (result.status != tess::PathStatus::Found || result.path.empty()) {
    std::cerr << "path query failed: " << result.status << '\n';
    return 1;
  }

  std::cout << "path: " << result.path << '\n';
  std::cout << "cost: " << result.cost << '\n';
  return 0;
}

// 5. When exceptions are enabled, report anything thrown at one boundary.
int main() {
#if TESS_HAS_EXCEPTIONS
  try {
    return run_example();
  } catch (const std::exception& error) {
    std::cerr << "quickstart failed: " << error.what() << "\n";
    return 1;
  }
#else
  return run_example();
#endif
}
```
<!-- /tess-snippet -->

It prints:

<!-- tess-output: quickstart source=examples/quickstart.cc -->
```text
path: [Coord3{0, 0, 0}, Coord3{1, 0, 0}, Coord3{2, 0, 0}, Coord3{2, 1, 0}]
cost: 3
```
<!-- /tess-output -->

### Build and run it

In a POSIX shell, with the release's portable header archive and a supported
C++20 compiler invoked as `c++` (verify the download against `SHA256SUMS` as
[Installation](packaging.md) shows):

```sh
curl -LO https://github.com/kindjie/tess/releases/download/v1.2.1/tess-1.2.1-headers.tar.gz
tar -xzf tess-1.2.1-headers.tar.gz
c++ -std=c++20 -Itess-1.2.1/include main.cc -o quickstart
./quickstart
```

Or from a clone of the repository (`git clone
https://github.com/kindjie/tess.git`, then `cd tess`), with CMake 3.25 or newer,
no downloads, and a single-config generator such as Ninja or Unix Makefiles:

```sh
cmake --preset examples
cmake --build --preset examples --target tess_quickstart
./build/examples/examples/tess_quickstart
```

A multi-config generator (Visual Studio, Ninja Multi-Config) builds the same
target but places the executable in a per-configuration subdirectory, so the
last line does not apply there.

To add tess to an existing build, use one CMake `FetchContent` block or an
installed package — see [Installation](packaging.md).

## Choose the smallest surface

- `<tess/pathfinding.h>` provides shapes, worlds, topology, and routing.
- `<tess/simulation.h>` adds queued operations, schedules, agents, and ECS
  concepts.
- `<tess/tess.h>` remains the compatibility umbrella.

All three are dependency-free. Optional EnTT and Flecs adapters, plus the
separate Dear ImGui panels, remain behind explicit integration headers and
compile definitions.

## Who is tess for?

- **Game and colony-sim developers** — construction can invalidate routes.
  Schedule topology updates and request replanning before movement.
  Queued edits give identical results across worker counts with deterministic,
  operation-local kernels. Start with the
  [tutorial](getting-started.md) and `examples/colony_2d.cc`.
- **Engine integrators** — a substrate that owns execution, not your
  loop: versioned [DeltaFrames](architecture/simulation.md) feed your
  renderer and [adapter concepts](architecture/ecs.md) bind your ECS.
- **Robotics prototypers** — occupancy grids, feasibility prechecks, and
  dirty-driven replanning with reproducible fixed-step runs; see the
  [robotics walkthrough](use-cases.md).
- **Headless simulation and research** — agent-based models and servers
  run the same loop with no renderer at all; see
  [use cases](use-cases.md) and the machine-adoption recipe in
  [for agents](for-agents.md).

## When to use tess, and when not

Use tess when:

- your world is a bounded 2D or 3D tile grid (orthogonal or diagonal, or a 2D
  axial-hex grid) and you want its storage, routing, and change tracking in a
  C++20 library while your application keeps the loop, entities, and
  presentation;
- many agents replan around edits, and you want reusable path work (route
  caches, batches, distance fields) and versioned change sets for a renderer;
- the world is too large to keep resident but its hot chunks fit a fixed memory
  budget, within the [limits of sparse residency](guide/residency.md); or
- you need queued edits whose results do not depend on worker count, given
  deterministic, operation-local kernels (see the
  [determinism policy](integration-policy.md#determinism-across-thread-counts)).

Look elsewhere when you need:

- a navigation mesh, continuous-space planning, velocity-obstacle steering,
  formation control, or globally optimal multi-agent plans;
- a renderer, physics engine, or entity-component system (tess adapts to EnTT,
  Flecs, or your own ECS, but is not one);
- identical results across machines, compilers, or standard libraries;
- a prebuilt tess library or a stable ABI: the 1.x promise is source
  compatibility, and every translation unit must be rebuilt with one tess
  version and one configuration; or
- a compiler older than C++20, or installation from the Conan Center or vcpkg
  registries, where tess is not published yet.

## Where next

<div class="grid cards" markdown>

- :material-school:{ .lg .middle } __Getting started__

    ---

    The concept ladder: shapes, schemas, worlds, writes, pathfinding,
    topology, and the schedule loop.

    [:octicons-arrow-right-24: Tutorial](getting-started.md)

- :material-school:{ .lg .middle } __Tutorials__

    ---

    Connected learning paths for basic routing, flow field steering, colony
    composition and diagnostics, sparse streaming, strategy selection, and
    congestion pricing.

    [:octicons-arrow-right-24: Explore tutorials](tutorials.md)

- :material-book-open-variant:{ .lg .middle } __Reference__

    ---

    Architecture contracts, terminology, compatibility evidence, and the
    generated C++ API.

    [:octicons-arrow-right-24: Reference map](reference.md)

- :material-speedometer:{ .lg .middle } __Performance__

    ---

    Representative medians and CI-enforced benchmark ceilings.

    [:octicons-arrow-right-24: Benchmarks](performance.md)

</div>

## Optional credit

If you use tess in research or a product, we'd appreciate an acknowledgment,
a link to the project, or the tess logo. You could include this in your
paper's acknowledgments, documentation, about page, or credits.

Suggested credit: "Pathfinding powered by tess" or "This work uses tess for
pathfinding and grid-based simulation."

Attribution beyond the notices required by the MIT License is entirely
optional.

[tess project](https://github.com/kindjie/tess) ·
[Logo for light backgrounds](assets/tess-logo.svg) ·
[Logo for dark backgrounds](assets/tess-logo-dark.svg)
