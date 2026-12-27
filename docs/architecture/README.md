---
description: >-
  The tess architecture reference: storage, topology, pathfinding,
  simulation, queued operations, persistence, ECS, GPU, and
  diagnostics, one maintained page per subsystem.
---

# Architecture

This directory contains maintained architecture documentation for the current
implementation.

The current surface includes sparse residency,
queued operations with result channels, the schedule with cadences and the
selectable parallel phase executor, movement classes with per-class topology
and transition providers, A* with the region-graph precheck, distance-field
products and caches, independently gated EnTT and Flecs adapters, the
custom-ECS seam, the versioned DeltaFrame render bridge, compile-gated
diagnostics, the GPU backend interface, and an optional stable-C-API WebGPU
backend.

Generated `tess/version.h` exposes `TESS_VERSION_MAJOR`,
`TESS_VERSION_MINOR`, `TESS_VERSION_PATCH`, `TESS_VERSION_PRERELEASE`, and
`TESS_VERSION_STRING`. The `library_version` value reports the same components
through `version`, including its `prerelease` member. A prerelease package can
be found without a version request, but deliberately rejects every versioned
`find_package` request so an RC cannot masquerade as stable `1.0.0`.

## Layer Map

Arrows point from foundations to the higher-level facilities they enable.
Optional adapters remain outside the dependency-free core surface.

```mermaid
flowchart TB
  accTitle: tess module dependency layers
  accDescr: Core and storage foundations support block operations and topology, which in turn support queued work, paths, and simulation.

  Core["Core: shapes, coordinates, keys"]
  Storage["Storage: schema, pages, worlds, residency"]
  Persistence["Persistence: versioned authoritative archives"]
  Block["Block: domains, views, write policies"]
  Query["Query: exact allocation-free spans"]
  Ops["Operations: queue, planner, executors, results"]
  Topology["Topology: movement classes and region graph"]
  Spatial["Spatial coordination: areas, assignment, local reservations"]
  Path["Path: searches, products, and caches"]
  Sim["Simulation: schedule, agents, movement, deltas"]
  Core --> Storage
  Storage --> Persistence
  Storage --> Block
  Core --> Query
  Storage --> Topology
  Block --> Ops
  Topology --> Path
  Topology --> Spatial
  Storage --> Path
  Ops --> Sim
  Path --> Sim
```

The dependency-free umbrella includes the generic ECS adapter, GPU descriptors
and backend interface, and diagnostics. EnTT, Flecs, Dear ImGui and WebGPU
integrations require explicit headers and the corresponding dependencies.

```mermaid
flowchart TB
  accTitle: Optional integration boundaries
  accDescr: The umbrella exposes generic interfaces. Consumers include integration headers and supply external dependencies separately.

  ECS["Generic ECS adapter"] --> Adapters["EnTT or Flecs"]
  GPU["GPU interface"] --> Backend["WebGPU"]
  Diagnostics["Diagnostics"] --> Panels["Dear ImGui panels"]
```

## Change Propagation

Mutations are useful downstream only when their metadata is declared
accurately. Different metadata guards different derived products.

### Dirty-Driven Work

World dirty metadata drives domain queries and presentation collection. Wake
`OnDirty` subscribers through `Schedule::notify_dirty` or a task result. The
simulation scheduler separately matches operation masks against its configured
pathing mask.

```mermaid
flowchart TB
  accTitle: Dirty-driven downstream work
  accDescr: Notifications wake schedule subscribers. Operation masks can request replanning. World metadata drives presentation collection.

  Signal["notify_dirty or task result"] --> Work["OnDirty tasks"]
  Operation["Matching operation mask"] --> Replan["Request path replanning"]
  Mutation["World dirty masks and bounds"] --> Collector["DeltaCollector invalidations"]
  Collector --> Frame["Publish DeltaFrame"]
```

### Region-Graph Freshness

```mermaid
flowchart TB
  accTitle: Region-graph freshness inputs
  accDescr: Topology versions and graph identity stamps decide whether precheck can trust connectivity or must fall back conservatively.

  TopologyDirty["mark_topology_dirty"] --> Version["Topology version"]
  Stamps["Residency, class, and provider stamps"] --> Freshness
  Version --> Freshness["Region-graph freshness"]
  Freshness --> Precheck["Trust precheck or fall back to A*"]
```

### Path-Cache Validity

Refresh or validate each retained cache according to its [pathfinding
contract](path.md). Direct unit route cache users must refresh before the
first lookup and after edits.

```mermaid
flowchart TB
  accTitle: Path cache validity inputs
  accDescr: Refresh and validation compare versions and sparse residency information with saved dependencies.

  ContentChange["Nonempty dirty mark or<br/>mark_content_changed"]
  ContentChange --> Version["Chunk content version"]
  Residency["Sparse residency generation"] --> Fingerprint
  Version --> Fingerprint["Cache fingerprint or product dependencies"]
  Fingerprint --> Decision["Reuse cached result or rebuild"]
```

Maintained notes for implemented areas:

- [Compatibility evidence](compatibility.md)
- [Shape, coordinate, and key foundation](shape.md)
- [Storage foundation](storage.md)
- [Persistence and compatibility](persistence.md)
- [Block foundation](block.md)
- [Exception-free builds](no-exceptions.md)
- [Span queries](query.md)
- [Maintenance scheduling](maintenance.md)
- [Queued operations foundation](queued-operations.md)
- [Topology foundation](topology.md)
- [Experimental composable navigation](navigation.md)
- [Path foundation](path.md)
- [Spatial coordination](spatial-coordination.md)
- [Simulation and scheduling](simulation.md)
- [Diagnostics foundation](diagnostics.md)
- [ECS integration](ecs.md)
- [GPU backend interface](gpu.md)

The umbrella header `tess/tess.h` exports the dependency-free core surface plus
the configured `TESS_VERSION_MAJOR`, `TESS_VERSION_MINOR`, and
`TESS_VERSION_PATCH` macros and their typed `tess::version` /
`tess::library_version` representation. Optional integrations that require
consumer-provided EnTT, Flecs, or Dear ImGui declarations are deliberately not
included; consumers include those adapter headers explicitly.

## Historical design intent (TDD archive)

The TDD archive preserves the original design intent behind each area.
These documents are non-authoritative: the maintained notes above and
the code are the source of truth for current behavior.

The archive is indexed in
[`docs/tdd/README.md`](https://github.com/kindjie/tess/blob/main/docs/tdd/README.md),
which is the single maintained list -- a second copy here drifted one entry
behind it, and only the real index is covered by `tests/test_tdd_index.py`.
