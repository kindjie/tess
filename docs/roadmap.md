---
description: >-
  What the tess C++20 library has released, what is open after 1.0, and
  what it deliberately will not become.
---

# Scope and roadmap

What is released, what is open after 1.0, and what tess will not become.
The [support policy](support.md) governs
stability; architecture documents describe the current checkout, the
[completion record][completion-plan] preserves the historical v0.5-v0.12
sequence, and the [release process][release-process] owns publication checks.

## Released in the 1.x line

The released 1.x line provides the features below. The
[architecture pages](architecture/README.md) describe the checkout used
to build this documentation. See the [release summaries and upgrade
guides](#the-10-11-and-12-releases) for changes between versions.

- **Worlds and storage:** compile-time shapes and field schemas, and dense and
  sparse [residency](guide/residency.md).
- **Edits:** queued operations with result channels, typed intent batches, and
  their version and invalidation policy.
- **Kernels and queries:** the block kernel layer, block-resolved lazy
  pipelines that fuse adapters into explicit terminals, and exact box,
  Euclidean-radius, and chunk-local span queries that emit allocation-free
  runs of tiles along x.
- **Topology:** region graphs, the reachability precheck, shortest coarse
  region and portal routes, chunk corridors, and caller-keyed area indexes
  that derive stable area summaries and adjacency.
- **Pathfinding:** A* with movement classes, weighted batches, distance-field
  products and caches, and dense weighted multi-goal products that are
  versioned, byte-budgeted, provider-aware, and reusable across runtime calls
  through an opt-in policy. Resolved regular and provider-composed
  transitions drive exact paths, fields, topology, caches, agents, and
  movement commit across orthogonal, clearance-preserving diagonal, and
  axial-hex worlds.
- **Agents and coordination:** deterministic tactical assignment and local
  move coordination (capacity-aware claims, caller-ranked destination
  reservations, coordinate congestion summaries). Two movement-commit tiers
  resolve contention between independently planned routes: joint movement
  admits a tick's moves together so agents never stack, with a
  caller-selected swap policy deciding whether a mutually blocked pair may
  exchange tiles. The opt-in PIBT tier (priority inheritance with
  backtracking) also lets a blocked agent yield off its route, which resolves
  a head-on that the default swap-forbidding policy leaves blocked.
- **Simulation:** the schedule loop, cooperative tickets that resume budgeted
  work across ticks, exact event streams that drive coalesced event-triggered
  cadences, the production worker-pool phase executor, and stable
  maintenance tasks, budgets, results, handles, structural customization,
  immediate execution, and an external fixed-slot chunk adapter for dense and
  sparse worlds. FIFO, queued-coalescing, dirty-bit, and virtual scheduling
  remain experimental.
- **Integration:** the EnTT, Flecs, and custom-ECS adapters, DeltaFrame render
  bridging, the GPU descriptor interface and optional WebGPU transport.
- **Persistence and tools:** versioned world archives of caller-selected
  scalar fields, stable chunk metadata, and compatibility identities in
  canonical little-endian form; exact loads preflight corruption and
  compatibility, surface schema changes as explicit migration requirements,
  and invalidate derived products. Compile-gated diagnostics and optional
  Dear ImGui helpers inspect dense and sparse world state and return
  caller-applied boolean field intents without a core UI dependency or direct
  editor mutation.

The final breaking 0.x release added explicit content-version
notification, retained and queue-produced route overlays, the 1.0 migration
spellings documented in the [upgrade guide](upgrade-1.0.md), and calibrated
budgeted-progress and maintenance evidence. The
[budgeted-progress record][budgeted-progress] preserves its staged design and
acceptance evidence.

## The 1.0, 1.1, and 1.2 releases

The [v0.13-to-v1.0 execution plan][pre-rc-plan] records the completed
prototype dispositions and the release checks. The compatibility snapshots
for RC.1, 1.0.0, 1.1.0, and 1.2.0 protect the stable surface. The 1.x
compatibility promise is defined in the [support policy](support.md).

`v1.1.0` corrects memory-safety and wrong-result defects found by a full
audit of 1.0.0, adds the `TESS_INSTALL` CMake option, and adds the
experimental navigation headers. Its stable header and public-name inventory
equals 1.0.0's. The [1.1 upgrade guide](upgrade-1.1.md) lists the behaviour
it corrected.

`v1.2.0` adds occupancy restoration from the ECS index and exact-key-only
unit route caching. It improves joint-admission scaling and corrects
four audit findings. `v1.2.1` speeds up archive checksums, grid expansion
and local graph updates, and makes seeded tie breaking apply on open floors.
The [1.2 upgrade guide](upgrade-1.2.md) lists the application-visible
changes of both.

## Open after 1.0

This list and the [future and deferred extensions](#future-and-deferred-extensions)
below together cover the work that tracked records leave open after `v1.0.0`:
this list holds release, evidence, and API dispositions, and the extensions
list holds design-level capabilities. None of it has a committed release or
ordering; each item names the record that owns it and the condition for
picking it up.

- **Clearance and radius products** — deferred because capability-specific
  topology changes caching, invalidation, and movement-class semantics
  ([execution plan][pre-rc-plan], authority-boundary dispositions).
- **Theta\* and any-angle paths** — deferred until line-of-sight, smoothing,
  timing, and route-validity contracts exist (same record).
- **Experimental maintenance schedulers** — FIFO, queued-coalescing,
  dirty-bit, and virtual scheduling stay experimental. The dirty-bit result
  is reconsidered only after a relevant implementation, adapter, benchmark,
  fixture, compiler, flag, or SDK change, with a newly frozen candidate and
  complete evidence legs ([maintenance evidence][maintenance-evidence]).
- **Experimental composable navigation** — see the
  [section below](#experimental-composable-navigation).
- **Central package registries** — the repository carries a Conan 2 recipe
  and a vcpkg overlay, but nothing has been proposed to Conan Center or the
  vcpkg registry ([installation guide](packaging.md#package-manager-status)).
  The [registry decision][registry-decision] puts Conan Center first, records
  a validated candidate recipe held pending a submission decision, and
  defers vcpkg until its maturity requirement can be met.
- **Benchmark ceiling recalibration** — families still on bootstrap
  ceilings are recalibrated once ten baseline artifacts carrying them exist
  ([calibration history][calibration]).
- **Testing and benchmarking redesign** — retiring the timing ceilings in
  favour of the shadow-mode paired sentinel run waits on its exit criteria:
  a full release cycle in shadow mode, the hosted-runner replay of the
  confirmed catch, and divergence and false-positive records; it is
  re-assessed after a release. Phase 6 (a generated performance page), the
  cold-cache and world-size matrix deferred from phase 8, and phase 9 (a
  separate comparative benchmark repository) are not started
  ([redesign plan][redesign]).
- **Discrepancy-aware allocation experiments** — a proposed research program,
  unscheduled ([program record][discrepancy]).

## Future and deferred extensions

The foundations named below may be released or landed on `main`, but the
extensions themselves do not exist as supported APIs. Do not build consumer
code that assumes they do.

- **Persistent maintenance**
  ([scheduler TDD][tdd-scheduler], [maintenance addendum][tdd-work]) — fixed
  cadences, dirty/manual/event triggers, exact event streams, and deterministic
  background continuation are released. Stable maintenance handles, immediate
  execution, structural customization, and an external dense-and-sparse chunk
  adapter are released in `v0.13.0`. FIFO, queued-coalescing, dirty-bit, and
  the virtual scheduler remain experimental; wider derived-system adapters
  and storage-owned handles remain future work.
- **Further spatial query acceleration**
  ([block TDD][tdd-block], [layout addendum][tdd-layout]) — resolved block-lazy
  pipelines and exact box/radius/chunk spans are released. Predicate bitsets,
  summaries, halos, and alternate layout experiments did not meet or have not
  yet been evaluated against their separate promotion gates.
- **Flow, congestion, and influence fields** ([TDD][tdd-flow]) — only
  distance fields, weighted persistent products, nearest-target queries, and
  coarse chunk corridors are released. Today's supported answer
  for congestion-aware routing: write congestion from your simulation
  into a cost field and route through a weighted movement class -- the
  measured recipe, its policies, and a browser laboratory are in the
  [congestion pricing guide](guide/congestion.md).
- **Additional GPU algorithms** ([TDD][tdd-gpu]) — the descriptor/concept
  layer and optional stable-C-API WebGPU transport are released. Consumers
  still provide algorithm pipelines and bindings, and the CPU stays
  authoritative.
- **Continuous crowd steering** ([project design][tdd-project]) — local
  reservation and congestion arbitration are released, but tess does not
  perform velocity-obstacle steering, formation control, or globally optimal
  multi-agent pathfinding.
- **Sparse backing-store persistence and full editor integration**
  ([project design][tdd-project]) — dense and resident-set world archives
  and bounded optional ImGui substrate tools are released. Durable non-resident
  chunk storage, picking, undo, general reflection, and game-specific meaning
  remain application-owned.
- **External grid benchmark data and the scenario oracle**
  ([TDD][tdd-benchdata]) — a harness-only design for community grid maps
  and scenario optima as opt-in fixtures and calibrated benchmarks. Strict
  parsers, inline fixtures, independent reference search, oracle bounds, and
  opt-in skip/strict behavior are released network-free. External acquisition
  remains gated on documented content rights.

## Out of scope

tess is not a renderer, physics engine, navigation-mesh generator, or
drop-in ECS, and does not intend to become one. It supplies the spatial
substrate; the application owns meaning, entities, and presentation.

## Experimental composable navigation

Native graph/grid composition, bounded exact queries and shared downstream-cost
guidance are under qualification. Stable promotion requires independent
correctness, compatibility, package and downstream evidence. See the
[experimental contract](architecture/navigation.md).

The dense label index grows as the search discovers nodes. Reverse guidance
iterates in discovery order. Use `guidance_at` for lookup and sort explicitly
if you need key order. Forward grid traversal reuses the selected candidate.
Reverse traversal preserves the forward edge's identity and cost.

[tdd-index]: https://github.com/kindjie/tess/blob/main/docs/tdd/README.md
[completion-plan]: https://github.com/kindjie/tess/blob/main/docs/planning/roadmap-completion.md
[release-process]: https://github.com/kindjie/tess/blob/main/docs/releasing.md
[budgeted-progress]: https://github.com/kindjie/tess/blob/main/docs/planning/budgeted-progress-benchmarks.md
[pre-rc-plan]: https://github.com/kindjie/tess/blob/main/docs/planning/v0.13-to-v1.0-execution-plan.md
[maintenance-evidence]: https://github.com/kindjie/tess/blob/main/docs/planning/evidence/v0.13/maintenance/README.md
[calibration]: https://github.com/kindjie/tess/blob/main/docs/planning/benchmark-calibration.md
[redesign]: https://github.com/kindjie/tess/blob/main/docs/planning/test-and-benchmark-redesign.md
[registry-decision]: https://github.com/kindjie/tess/blob/main/docs/decisions/CHANGELOG.md#2026-08-21---sequence-central-package-registries-around-10
[discrepancy]: https://github.com/kindjie/tess/blob/main/docs/planning/discrepancy-allocation-experiments.md
[tdd-scheduler]: https://github.com/kindjie/tess/blob/main/docs/tdd/simulation-scheduler.md
[tdd-block]: https://github.com/kindjie/tess/blob/main/docs/tdd/block-kernel-pipeline.md
[tdd-benchdata]: https://github.com/kindjie/tess/blob/main/docs/tdd/grid-benchmark-data-and-scenario-oracle.md
[tdd-flow]: https://github.com/kindjie/tess/blob/main/docs/tdd/flow-distance-fields.md
[tdd-work]: https://github.com/kindjie/tess/blob/main/docs/tdd/tdd_addendum_work_contracts.md
[tdd-gpu]: https://github.com/kindjie/tess/blob/main/docs/tdd/gpu-backend-interface.md
[tdd-project]: https://github.com/kindjie/tess/blob/main/docs/tdd/project-design.md
[tdd-layout]: https://github.com/kindjie/tess/blob/main/docs/tdd/tdd_addendum_tile_layout_bench_takeaways.md
