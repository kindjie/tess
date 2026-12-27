---
description: >-
  Topology in tess: region graphs, movement classes, passability and
  cost expressions, and the reachability precheck.
---

# Topology Foundation

The current topology layer is a local chunk-region foundation. It lives under
`include/tess/topology/` and is exported by `tess/tess.h`.

## Region Graph Pipeline

### Construction

Local labeling depends only on resident chunks and the normalized movement
class predicate.

```mermaid
flowchart TB
  accTitle: Local topology construction
  accDescr: A movement predicate labels connected regions inside each resident chunk and records exits at chunk boundaries.

  Inputs["Resident chunks plus movement class"]
  Local["Flood-fill local regions per chunk"]
  Exits["Record boundary exits"]
  Inputs --> Local --> Exits
```

The graph builder then combines ordinary boundary adjacency with optional
provider transitions.

```mermaid
flowchart TB
  accTitle: Region-graph assembly
  accDescr: Boundary exits and provider transitions become portals, a dense region index, and CSR adjacency used by reachability queries.

  Sources["Boundary exits plus transition provider"]
  Portals["Pair exits and add provider transitions"]
  Index["Build dense region index and CSR adjacency"]
  Graph["Stamped RegionGraph"]
  Query["reachable and precheck_path"]
  Sources --> Portals --> Index --> Graph --> Query
```

Long-distance queries can reconstruct a coarse region route and its chunk
corridor without touching tile-scale search.

```mermaid
flowchart LR
  Graph["Fresh RegionGraph"] --> Route["coarse_path BFS"]
  Route --> Regions["Ordered regions and portals"]
  Route --> Corridor["Unique corridor chunks and clipped bounds"]
```

### Incremental Updates

```mermaid
stateDiagram-v2
  accTitle: Region-graph incremental update
  accDescr: Dirty chunks are patched only while graph stamps match; otherwise the builder performs a full rebuild.

  [*] --> CheckStamps: dirty chunks plus face neighbors
  CheckStamps --> Patch: stamps match
  CheckStamps --> FullRebuild: stamp mismatch
  Patch --> Reindex: relabel and replace affected portals
  Reindex --> [*]: rebuild dense index and CSR adjacency
  FullRebuild --> [*]
```

## Public Surface

- `LocalRegionId` identifies one passable connected component inside one
  chunk. Ids are 1-based: `invalid_local_region` (value 0) is used for
  impassable tiles and invalid lookups, and id N maps to `regions()[N - 1]`.
- `LocalRegion` summarizes one local region with tile count, world-space
  bounds, and boundary-exit count.
- `LocalBoundaryExit` records one passable local boundary tile that has an
  adjacent resident chunk in the compile-time shape, including which
  `BoundaryFace` it crosses (six orthogonal faces plus the two axial-hex
  diagonal seams) and the target `ChunkKey`.
- `LocalChunkTopology` owns local region labels, region summaries, boundary
  exits, the chunk key, and the captured chunk topology version.
  `region(LocalRegionId)` is the checked accessor for the 1-based id
  convention; it returns `nullptr` for invalid or out-of-range ids.
- `LocalTopologyScratch` owns reusable flood-fill stack storage.
- `RegionRef` identifies a local region in a specific chunk.
- `RegionPortal` records one directed passable transition between neighboring
  chunk-local regions.
- `CoarsePathResult` returns a deterministic shortest ordered region path,
  its connecting portals, the unique chunk corridor in route order, clipped
  corridor bounds, and the number of visited regions. All spans borrow the
  supplied `RegionGraphScratch` until its next traversal.
- `RegionGraphT<Residency>` owns all local chunk topologies, paired directed
  portals, and a global region index with a CSR portal adjacency.
  `region_count()` reports the index size and `region_index(RegionRef)` maps a
  region reference to its index (`invalid_region_index` for invalid or
  out-of-range references). It is a class template on the world residency
  policy: `RegionGraph` (the alias `RegionGraphT<AlwaysResident>`) is the dense
  graph and indexes its containers directly by chunk key; `SparseRegionGraph`
  (`RegionGraphT<SparseResident>`) is built only over a world's resident chunk
  set, sized by the resident count rather than the total chunk count, and
  resolves a chunk key to a local index through a frozen, sorted key table
  (`std::lower_bound`) so the graph is self-contained and cannot be invalidated
  by later eviction. All existing dense call sites are unchanged via the alias,
  and dense codegen is byte-identical (every sparse branch is behind
  `if constexpr`; the sparse-only state is empty for a dense graph).
- `RegionGraphScratch` owns reusable reachability traversal storage with
  epoch-stamped visited marks.
- `TopologyBuildResult` summarizes a local build or graph update that can fail:
  a
  `TopologyStatus` (`Built`, `InvalidChunk` for an out-of-range chunk key,
  or `MissingChunk` when a sparse local build names a valid non-resident
  chunk), region count, passable tile count, boundary exit count, and the
  sum of the captured chunk topology versions. The sum is an aggregate
  comparison value, not itself a `TopologyVersion`.
  `build_local_chunk_topology` and `update_region_graph` return it.
- `RegionGraphBuildResult` is the same counts and topology-version sum
  **without** a status, and
  `build_region_graph` returns it. That build cannot fail: the dense
  branch iterates keys `0..chunk_count`, so `InvalidChunk` cannot arise
  and `MissingChunk` does not exist under `AlwaysResident`; the sparse
  branch builds from `resident_chunk_keys()`, which are in-world and
  resident by construction. Sharing a status-bearing type with the
  operations that can fail invited callers to branch on a value that is
  invariantly `Built`, and 45 assertions across six test files did
  exactly that. An update that falls back to a full rebuild converts the
  result, reporting `Built`.
- `build_local_chunk_topology<World, ClassOrTag>(world, chunk, scratch,
  topology)` labels passable connected components for one chunk and records
  boundary exits. A sparse build rejects a non-resident chunk before accessing
  page storage and returns `MissingChunk` with an empty topology. The second
  template argument is a movement class OR a raw passable tag: a raw tag
  normalizes to the `UnitCostFieldMovement` identity class,
  whose flood stays the byte-identical legacy `field_span` scan; a composed
  class evaluates its predicate on the resolved page per tile.
- `build_region_graph<World, ClassOrTag>(world, scratch, graph, provider =
  AdjacentTransitions{})` rebuilds local topology, pairs boundary exits whose
  neighbor tile is passable, appends the transition provider's extra directed
  portals (see Transition Providers below), and rebuilds the region index and
  CSR adjacency. It also stamps the graph with the normalized movement-class
  identity (see `matches_class` below) and the provider type, live stateful
  instance, and revision.
  Portal
  pairing needs no class awareness: it queries labels, so per-class labels
  yield per-class portals automatically. The graph type is deduced from
  the world's residency: a dense world rebuilds every chunk; a sparse world
  builds only its resident chunks (sorted ascending) and freezes their keys and
  residency generations onto the graph. Construction publishes directly into
  caller storage; if an allocation or provider exception interrupts the full
  build, it clears the partial graph and advances its revision so freshness
  checks cannot accept torn labels, portals, or CSR adjacency.
- `update_region_graph<World, ClassOrTag>(world, scratch, graph,
  dirty_chunks, provider = AdjacentTransitions{})` incrementally patches a
  built graph after passability edits
  confined to the dirty chunks and returns the same aggregate result a full
  rebuild would. On a sparse world it first checks the frozen residency
  snapshot (resident count plus per-key generation); any residency change since
  the build forces a full rebuild rather than trusting a stale graph. A
  movement-class mismatch (the graph was built for a different class) likewise
  forces a full rebuild with the requested class's labels, as does a
  transition-provider type, live instance, or revision mismatch
  (`matches_provider`).
- `RegionGraphT::matches_class<ClassOrTag>()` reports whether the graph was
  built for the given class (normalized, so a raw tag and its `UnitCostFieldMovement`
  identity agree). The stamp is a runtime class-identity token captured at
  build time, mirroring the shape binding: the graph type encodes neither, so
  a graph labeled for one class must never answer reachability for another.
  False until the first build.
- `reachable<Shape>(graph, request, scratch)` checks whether two
  coordinates are connected through local regions and paired portals. It
  returns a `ReachabilityResult`: a `ReachabilityStatus` (`Reachable`,
  `Unreachable`, `InvalidStart`, or `InvalidGoal`) plus the number of visited
  regions. On a sparse graph it also returns `Indeterminate`: a non-resident
  endpoint, or a BFS that exhausts without reaching the goal while touching a
  region that exits into a non-resident chunk, yields `Indeterminate` rather
  than a wrong `Unreachable`. A route found within the resident set still wins
  (`Reachable`), and a component fully enclosed by resident walls is a definite
  `Unreachable`.
- `coarse_path<Shape>(graph, request, scratch)` uses the same stamped
  region graph but retains BFS parents to reconstruct a shortest coarse route.
  Dense and sparse graphs share the API. A sparse route found entirely in the
  resident set is returned normally; an exhausted component touching missing
  topology is `Indeterminate` and returns no partial corridor.
- `is_region_graph_fresh(world, graph)` reports, without mutating anything,
  whether a built graph still matches the world: every chunk's stored topology
  version is current (dense and sparse) and, on a sparse world, the frozen
  residency snapshot still holds (resident count plus per-key generation). It
  recomputes the same staleness test `update_region_graph` applies internally,
  so a reachability precheck can consult it and fall back to A* on a stale
  graph rather than trust a definitive but outdated `Unreachable`. Allocation-
  free; O(chunk_count) dense, O(resident_count) sparse.
- `is_region_graph_fresh_for<ClassOrTag>(world, graph)` is the class-aware
  form: additionally requires `matches_class<ClassOrTag>()`, so a graph
  labeled for another movement class is not fresh for this one even when every
  topology version is current — its labels answer a different passability
  question. The class is the explicit first template argument; `World` stays
  deduced.

## Behavior

Orthogonal local topology uses six axis-adjacent movement inside one chunk:

```text
+x, -x, +y, -y, +z, -z
```

Degenerate axes naturally have no local neighbor candidates. Boundary exits
are emitted only when the passable boundary tile has a neighboring chunk inside
the compile-time shape, so single-chunk and degenerate-axis worlds do not
create synthetic exits.

Axial-hex topology instead uses its six regular axial directions, including
the two cross-axis chunk seams. Diagonal policies retain orthogonal local
components because every legal diagonal has a clear face-connected route;
this projection preserves reachability while exact path costs still use the
diagonal model.

The builder treats the passability field as boolean-like. Impassable tiles keep
`invalid_local_region`. Region IDs are assigned deterministically in increasing
local tile order, then depth-first flood fill order. The result captures
`world.meta(chunk).topology_version`; the build does not mutate dirty masks,
content versions, or topology versions.

`RegionGraph` pairs exits by looking at the adjacent world coordinate across
each boundary exit. If that tile belongs to a passable local region in the
neighboring chunk, a directed `RegionPortal` is emitted. Portals are stored
in canonical build order: ascending from-chunk, then boundary-exit order
within the chunk. After pairing, the builder assigns every region a dense
global index (per-chunk prefix sums over 1-based local ids) and fills a CSR
adjacency over portals, preserving portal order within each from-region
bucket for deterministic traversal.

Reachability first maps endpoints to local regions, rejects blocked or
out-of-shape endpoints, and then runs the traversal over the CSR adjacency
using dense region indices and epoch-stamped visited marks, which makes one
query O(regions + portals) instead of rescanning the portal array per
frontier pop. Visited-region counts are unchanged from the portal-scan
implementation because the CSR buckets preserve portal order.

Coarse path traversal preserves that CSR order, so ties resolve
deterministically. Its corridor is the first-occurrence order of chunks on the
region route; bounds cover those complete chunks and clip partial edge chunks
to the compile-time shape. Callers may use the exact chunk list for corridor
selection or its conservative bounding box to bound an existing field query.

`update_region_graph` patches a built graph in place. It re-runs
`build_local_chunk_topology` for each dirty chunk, drops every portal
originating from a dirty chunk or one of its face neighbors in one filtered
pass, re-derives those chunks' portals from their boundary exits, and
merges them with the retained portals by from-chunk to restore canonical build
order before rebuilding the dense index and CSR adjacency. The result is identical to a
fresh `build_region_graph` over the edited world, including portal order.
Dense and sparse incremental patches retain locality rather than copying every
unchanged tile label. If an exception occurs before local mutation, the graph
is untouched. If it occurs after mutation begins, the graph is cleared and its
revision advances, so consumers must rebuild and can never observe mixed
labels, portals, CSR adjacency, or sparse missing-region flags.
An empty dirty set is a no-op; a dirty set covering all chunks is
equivalent to a full build. Passing a graph that was never built for the
world shape falls back to a full build, and an out-of-range dirty chunk is
rejected with `InvalidChunk` before any mutation.

## Movement Vocabulary

`include/tess/topology/movement_class.h` (namespace `tess::movement`) defines a
compile-time DSL for describing how a class of agent moves, so labeling,
pathfinding, and commit validation can share ONE vocabulary. A
`MovementClass<PassExpr, CostExpr, StepPolicy>` fuses a passability predicate,
an entry-cost expression, and a regular-step policy. `StepPolicy` defaults to
`DefaultSteps`, so existing two-argument declarations retain their type and
behavior. Each expression is composed from typed-field leaves that read the
constexpr `ChunkPage::field<Tag>(LocalTileId)` at the `(page, tile)` seam
(world-scope accessors are not constexpr). The whole predicate inlines to the
same `&&`/`||`/`!` a hand-written cast emits, so threading a class through the
hot paths keeps single-field codegen.

Every movement class derives from `movement_class_tag`; the tag is the public
marker used by compile-time validation and normalization.

- Step policies: `DefaultSteps` selects the lattice default;
  `DiagonalSteps<CornerRule>` selects clearance-preserving diagonals with
  `RequireBothClear` or `RequireOneClear`. `step_policy_of<Class>` supplies
  `DefaultSteps` for legacy custom classes without a member, while
  `StepPolicyFor<Policy, Shape>` rejects diagonals unless the shape is an
  orthogonal lattice with exactly two effective axes. Policy types expose
  fixed `StepPolicyIdentity` and positive fixed-point cost scales;
  `ValidCornerRule` closes the diagonal rules, while
  `step_policy_identity`, `step_policy_identity_of`, and `step_policy_of`
  expose their normalized identities.
- Boolean terms: `Field<Tag>` (truthy), `NotZero<Tag>` (non-zero integral),
  `Not<Term>`, `AllOf<Terms...>`, `AnyOf<Terms...>`.
- Cost expressions (0 == impassable, u32-saturated): `UnitCost`,
  `ConstantCost<N>`, `FieldCost<CostTag>`, `SelectCost<SelTag, WhenSet,
  WhenClear>`, `OverlayCost<Base, Overlay>`. `normalize_cost` is
  byte-exact with the weighted A* leaf. All of them are stable
  `tess::movement` names in `include/tess/topology/movement_class.h`.
  `OverlayCost` prices a base cost with
  an additive overlay — terrain plus a congestion price or a toll. It is
  zero if and only if its base is zero, so an overlay never makes
  impassable ground enterable; that is the same rule the forward probe
  applies where a provider's cost meets a class's entry cost. Its
  overlay operand is the one place in this vocabulary where zero means
  "no surcharge" rather than impassable, so the operands are not
  interchangeable. Absorption is a backstop, not a substitute for
  `NotZero<BaseTag>` in the passability predicate: that is what keeps
  the region graph exact, and the minimum-step APIs that substitute
  `UnitCost` for a class's cost expression see only the predicate.
- Field-backed adapters: `UnitCostFieldMovement<PassableTag>` carries the raw
  tag and a `passable_span` fast path so the identity region flood remains a
  byte-identical `field_span` scan;
  `PositiveCostFieldMovement<PassableTag, CostTag>` folds positive entry cost
  into passability. `movement_class_of<T>` normalizes a raw unit-cost tag or an
  explicit movement class.
- `MovementClassFor<Class, Page>` checks the full predicate/cost contract;
  `HasPassableSpan<Class>` identifies the single-field fast path used by
  compatible topology and path builders.

Per-class region labeling and the graph class stamp are wired: the
labeling builders take a class or tag, and `RegionGraphT` records the
normalized class identity it was built for. Precheck agreement, commit
validation, and the class-aware agent tick plus runtime class binding
thread the same vocabulary through the path layer.

## Resolved Transitions

`ResolvedTransitionModel<World, ClassOrTag, Provider>` is the shared,
allocation-free edge authority used by exact search, reverse fields, field
products, topology, caches, path agents, and movement validation.
`ForwardTransitionModelFor` and `ReverseTransitionModelFor` check its hot
callback contracts. Each
`TransitionProbe` reports the target, compact cost, `TransitionKind`, and
three-valued `TransitionAvailability` (`Legal`, `Blocked`, or
`MissingTopology`).

Orthogonal default steps retain `+x, -x, +y, -y, +z, -z` order and scale one.
Diagonal policies emit face steps first and then four planar diagonals, use
128/181 fixed-point cardinal/diagonal costs, and test the movement class on
both clearance tiles according to the selected corner rule. Axial-hex default
steps emit `(+1,0), (-1,0), (0,+1), (0,-1), (+1,-1), (-1,+1)` at scale one.
Model identity includes normalized class, lattice identity/version, step
policy, cost scale, provider type, live stateful-provider instance, and
revision; fields, products, graphs, and caches reject a mismatched stamp.
Regular transitions are enumerated before special transitions.

## Transition Providers

`include/tess/topology/transition_provider.h` defines the
`TransitionProviderFor<P, World>` concept: a provider contributes EXTRA
directed tile-to-tile transitions to the region graph beyond the built-in
six-axis face adjacency (stairs, ladders, and similar special movement).
`build_region_graph` and `update_region_graph` take an optional trailing
provider (default `AdjacentTransitions`, which contributes nothing and is
byte-identical to the providerless build). The builders enumerate a provider
by chunk (`for_each_transition(world, chunk, sink)`, `from` inside the
chunk) and append one directed `RegionPortal` per transition whose endpoints
both resolve to labeled regions — so provider edges are automatically
per-class, and a bidirectional passage emits each direction from its own
chunk. The landing tile must lie inside the world, in the same chunk or in
a regular-step neighbor chunk. This includes the orthogonal faces and the
two diagonal chunk seams for axial hexes. Graph builders silently drop
transitions with a misowned source or an out-of-range landing in every
build. Incremental updates re-derive portals over that same neighborhood. The
provider type, live stateful object identity, and revision are stamped like the
movement class (`matches_provider`). Empty providers use a null instance and
revision zero. A stateful provider must remain at an address-stable location while the
graph can be reused, expose
`transition_revision() const noexcept -> std::uint64_t`, and advance it
whenever its emitted edge set can change; `update_region_graph` falls back to
a full rebuild when any provider stamp changes. Clear the graph before ending
the provider's lifetime so placement-new address reuse cannot recreate the
same instance/revision stamp. On a sparse world, an eligible provider
transition landing in a non-resident chunk marks its origin region as
reaching missing topology, so reachability
degrades to `Indeterminate` rather than a wrong `Unreachable`; that
reaches-missing pass re-enumerates every resident chunk's provider
transitions after each build or incremental update (index flags are
reassigned wholesale), so a provider's enumeration cost bounds sparse
update cost regardless of the dirty-set size.

Exact forward search additionally requires
`ForwardTransitionProviderFor<P, World>` and allocation-free
`for_each_forward(world, origin, sink)` enumeration. Reverse fields require
`ReverseTransitionProviderFor<P, World>` and
`for_each_reverse(world, target, sink)`. The chunk-neighborhood rule is
enforced by graph construction. A provider that violates it can get
`Unreachable` from the region graph and `precheck_path` even when tile
search can use the edge through per-coordinate enumeration. The resolved
reverse model checks that
the forward destination `target` is resident and passable before enumerating
its predecessors, so direct external use has the same legality as forward
enumeration instead of relying on a field builder's seed/frontier invariant.
Each sink receives a
`SpecialTransitionCandidate` containing the other endpoint, a positive cost
in unscaled movement-class entry-cost units, and an optional
`missing_topology` marker. The resolved model applies its cardinal scale; a
provider must not pre-scale the value. A zero edge cost contributes no legal
edge. The forward destination must also have a positive movement-class entry
cost; provider pricing does not override the cost expression's impassable
sentinel, even when a legacy passability predicate ignores cost.
Providers may publish `maximum_transition_cost` as a sound compile-time bound.
The empty and stair providers implement both exact contracts; topology-only
custom providers remain valid for graph construction.

## Stairs

`StairTransitions<StairTag>` is the concrete vertical provider: an integral
`StairTag` field holds a `StairDirection` (`None`/`PositiveX`/`NegativeX`/
`PositiveY`/`NegativeY`), and a non-`None` tile is the FOOT of a stair whose
landing is one step in that direction and one z-level up. The offset is
deliberate — two vertically stacked passable tiles are already six-axis
adjacent, so a same-column stair would add nothing. Each stair contributes
both directions, each emitted from the chunk owning its origin tile (the down
direction from the landing's chunk, which is the foot's chunk or its +z face
neighbor), so incremental re-derivation holds. Whether either endpoint is
traversable stays a movement-class question: stair edges are automatically
per-class through the label filter. Limit: a landing that would cross two
chunk boundaries at once (sideways off the chunk's x/y edge AND up off its
top z layer) violates the face-neighbor contract and contributes nothing;
place the foot so the landing stays within face-neighbor range.
Crossing only a sideways x/y chunk boundary is supported when the landing
stays below the foot chunk's top z layer; both directions are attributed to
their respective origin chunks.
Each stair edge has provider cost one, so it costs one cardinal step under any
resolved step policy and does not inherit the landing tile's terrain cost.

## Deliberate Limits

The historical transition-model TDD proposed a broad public capability-trait
catalog. The maintained API currently exposes only capabilities required by
implemented optimizations: step-policy constants, provider concepts and
maximum cost, model stamps, and `path_cost_range_assessment`. Specialized open
set, direct-probe, symmetry, and dependency-radius traits remain deferred
until an algorithm consumes them; custom models therefore stay on conservative
paths instead of depending on speculative traits.

This slice does not implement a dirty rebuild queue. The portal graph stores directed
portals only; incremental updates require the caller to supply the dirty
chunk set, and provider transitions must stay within regular-step neighbor
range.

### Field edits do not make a graph stale

Freshness compares recorded chunk topology versions, residency generations,
the shape, and the class and provider stamps. **A raw field write advances
none of them** — only `mark_topology_dirty` and `mark_topology_rebuilt` move
a chunk's `topology_version`. Editing a field that a movement class or its
provider reads, such as opening a wall or placing a stair, therefore leaves
a previously built graph reporting fresh.

The consequence is not a stale-but-conservative answer. `precheck_path`
returns a *definitive* `Unreachable`, `precheck_rules_out_path` is true, and
the runtime's precheck pass records `NoPath` and skips the search — so a
route the edit just opened is never found. Provider stamps cannot cover this
in general: an empty provider such as `StairTransitions` has a null instance
identity and a zero revision, and both compare equal across any edit.

**After editing any field a movement class or provider reads, mark every
chunk whose transitions can change topology-dirty and rebuild** before
relying on the graph.

For a movement class, that is the chunk owning the edited tile and, where
the edit changes a boundary tile, its face neighbours. **For a provider it
can be more.** `TransitionProviderFor` constrains where an emitted edge's
endpoints may lie, but it does not constrain which world fields the
enumeration may read: a provider is free to emit an edge out of chunk A
based on a field in some unrelated chunk B. Dirtying only B then
re-enumerates B and its neighbours, leaves A's edge stale, and — because
B's recorded topology version now matches again — leaves the graph reporting
fresh. So for a provider whose enumeration reads outside the emitting chunk,
either mark every chunk whose outgoing transitions the edit can change as
topology-dirty,
give the provider a revision (a changed `transition_revision` forces a full
rebuild), or rebuild outright. The built-in `StairTransitions` reads only
the emitting chunk's own field, so for it the owning chunk plus face
neighbours is sufficient.

This is the same explicit-dirty-set contract as the rest of incremental
rebuilding, and it is a caller obligation by design rather than an
oversight: bumping a topology version on every field write would put that
cost on the hot write path.
