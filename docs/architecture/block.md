---
description: >-
  Block kernel layer of the tess C++20 library: resolved lazy pipelines,
  fused terminals, and allocation-free span queries.
---

# Block Foundation

The current block layer is a minimal serial domain executor over world
storage. It compiles against always-resident and sparse worlds, and on a
sparse world it visits only resident chunks (see
[Sparse worlds](#sparse-worlds)). It lives in `include/tess/block/block.h`
and is exported by `tess/tess.h`.

## Public Surface

- `WritePolicy` records intended write discipline: `ReadOnly`,
  `UniquePerTile`, `UniquePerChunk`, and `Unsafe`.
  `is_valid_write_policy(policy)` validates a runtime policy value against
  that enumerator set.
- `ChunkDomain` is a non-owning `std::span<const ChunkKey>` wrapper.
- `OwnedChunkDomain` owns sorted chunk keys returned by allocating domain
  builders and can be adapted to `ChunkDomain` while the owner lives.
- `chunk_domain(span)` adapts a prebuilt key span without allocation.
- `explicit_chunk_domain(span)` copies and sorts explicit keys in ascending
  `ChunkKey` order.
- `dirty_chunk_domain(world, mask)` and `active_chunk_domain(world, mask)`
  return owning domains using the world's current dirty and active
  metadata queries.
- `BlockScratch` owns caller-reusable temporary storage backed by a heap
  `std::byte[]` buffer aligned for `std::max_align_t`. `reserve_bytes(bytes)`
  grows the backing store when needed by allocating a fresh buffer: growth
  invalidates previously returned spans and does not preserve contents,
  while `used_bytes()` accounting carries over. `reset()` rewinds the bump
  offset, and `capacity_bytes()`, `used_bytes()`, and `remaining_bytes()`
  expose byte accounting. The class is move-only.
- `BlockScratch::reserve_bytes_checked(bytes)` returns `ReserveStatus` and
  leaves the object unchanged when rounded capacity would overflow. The
  existing `reserve_bytes(bytes)` retains `std::bad_alloc` in enabled builds
  and fails fast for that deterministic error when exceptions are disabled.
- `BlockScratch::allocate<T>(count)` returns an aligned `std::span<T>` from
  the current bump offset. It does not allocate when existing capacity is
  sufficient. Zero-count requests, byte-count overflow, and capacity
  exhaustion all return an empty span and leave `used_bytes()` unchanged.
  `T` must be trivially default-constructible and trivially destructible
  (implicit-lifetime), so the spans over the implicitly created objects in
  the `std::byte` array storage are well-defined.
- `BlockDiagnostics` owns caller-reusable counters for serial block execution.
  It currently records `scratch_allocation_failures`, with explicit
  `record_scratch_allocation_failure()` and `reset()` calls.
- `BlockCtx<World, Policy>` is a non-owning serial execution context over a
  world, `ChunkDomain`, compile-time `WritePolicy`, and optional
  `BlockScratch` and `BlockDiagnostics`. Callers must keep the world, domain
  key storage, scratch storage, and diagnostics storage alive for the context
  lifetime.
- `block_ctx<Policy>(world, domain)` constructs a policy-typed `BlockCtx`
  without allocation.
- `block_ctx<Policy>(world, domain, scratch)` constructs a policy-typed
  `BlockCtx` with a non-owning scratch pointer.
- `block_ctx<Policy>(world, domain, diagnostics)` constructs a policy-typed
  `BlockCtx` with a non-owning diagnostics pointer.
- `block_ctx<Policy>(world, domain, scratch, diagnostics)` constructs a
  policy-typed `BlockCtx` with both optional caller-owned facilities.
- `BlockCtx::world()`, `domain()`, `policy()`, `size()`, and `empty()` expose
  the context inputs and domain state.
- `BlockCtx::scratch()` returns the optional scratch pointer, and
  `BlockCtx::reset_scratch()` rewinds it when present. Context iteration does
  not reset scratch automatically; callers choose whether scratch lifetime is
  per domain, per chunk, or per algorithm.
- `BlockCtx::diagnostics()` returns the optional diagnostics pointer, and
  `BlockCtx::reset_diagnostics()` clears it when present. Scratch exhaustion is
  still reported explicitly by caller code after `allocate<T>` returns an empty
  span.
- `BlockCtx::chunk_view(key)` returns an explicit chunk view for a chunk key.
  `ReadOnly` contexts expose `ChunkView<const World>` even when the stored
  world object is mutable. Other current policies expose `ChunkView<World>`.
- `BlockCtx::for_each_chunk(fn)` walks the domain serially and invokes
  `fn(view)` with the policy-selected view type.
- `for_each_chunk<Policy>(world, domain, fn)` constructs a policy-typed
  context and walks the domain serially without allocation.
- `for_each_chunk(world, domain, policy, fn)` validates and dispatches the
  runtime policy. `ReadOnly` invokes `fn(view)` with `ChunkView<const World>`
  for mutable worlds; other current policies invoke `ChunkView<World>`. Because
  the policy is runtime but the callback type is compile-time, callbacks passed
  to this overload must accept the selected policy view type; selecting an
  invalid runtime policy value or incompatible callback/policy pair is a
  programmer error and fails fast with a diagnostic in every build. Prefer
  `for_each_chunk<Policy>(world, domain, fn)` or `BlockCtx<World, Policy>`
  when the policy is already known.
- Parallel-ready ownership validation currently lives above the raw block API
  in queued-operation phase planning. `plan_parallel_execution_phases(plan)`
  accepts only `ReadOnly` and `UniquePerChunk` planned operations, keeps
  same-chunk mutable work in separate phases, and rejects `UniquePerTile` until
  tile subdomains exist.
- `ChunkView<World>` exposes the resolved page, metadata, key, chunk
  coordinate, chunk bounds, typed field spans through `ChunkPage`, and
  chunk-local tile helpers.
- `ChunkView<World>::local_coord(LocalTileId)` and
  `ChunkView<World>::local_tile_id(LocalCoord3)` convert local tile positions
  using row-major chunk-local order.
- `ChunkView<World>::local_bounds()` returns the signed local candidate box
  `{Coord3{0, 0, 0}, ShapeTraits<Shape>::chunk}`.
- `ChunkView<World>::contains_local(Coord3)` and
  `ChunkView<World>::try_local_coord(Coord3)` validate signed local candidate
  coordinates before converting them to unsigned `LocalCoord3`.
- `ChunkView<World>::is_boundary(LocalCoord3)` reports whether a valid local
  tile touches any non-degenerate chunk face, and
  `ChunkView<World>::is_interior(LocalCoord3)` is its inverse for valid local
  coordinates. Axes with chunk extent `1` do not make every tile a boundary.
- `ChunkView<World>::world_coord(LocalCoord3)` and
  `ChunkView<World>::world_coord(LocalTileId)` convert local positions to
  world coordinates for the current chunk.
- `ChunkView<World>::world_coord(Coord3)` converts signed local candidates,
  including one-step-out candidates, to world coordinates for the current
  chunk.
- `ChunkView<World>::for_each_tile(fn)` invokes
  `fn(LocalTileId, LocalCoord3)` for every local tile in ascending
  `LocalTileId` order.
- `block_tiles(ctx)` and `block_chunks(ctx)` begin block-preserving lazy
  pipelines. `filter`, `map`, and `flat_map` compose at compile time; no
  intermediate collection is created. `block_tiles` emits `BlockTile` values
  with the resolved chunk view, local id and coordinate, and world coordinate.
  A pipeline owns its cheap `BlockCtx` value, so a temporary
  `block_ctx(...)` is safe. The context still borrows the world, domain-key
  storage, scratch, and diagnostics, which must outlive the terminal.
- `pipeline_from(span)` applies the same lazy adapters to caller-owned
  sequences and frontiers.
- `flat_map` preserves whether its mapper returned a range by reference and
  extends a returned temporary through the nested iteration. Mutating a
  referenced range through the terminal therefore affects the caller-owned
  range rather than an implicit copy.
- `Pipeline::for_each` and `Pipeline::reduce` are fused terminals.
  `collect_into` uses caller-owned bounded storage and reports both written
  and required counts through `PipelineCollectResult`.
  `to_sequence_allocating` is the deliberately explicit allocating terminal.
- `PipelineDiagnostics` records blocks and items read, items filtered and
  emitted, explicit materializations, and bounded-capacity failures. It is
  optional and caller-owned.

Iteration is deterministic when domains are produced by the provided builders:
each sorts by ascending `ChunkKey`. That matters on sparse worlds, where the
underlying scans enumerate in residency order — a function of load and
eviction history rather than of world content — so a domain built from a raw
scan is not reproducible across runs and a non-commutative kernel would not
be either. The builders already allocate a vector and absorb the sort; the
scans stay unordered. `dirty_chunks()`/`active_chunks()` return a newly
allocated vector, so only the caller-owned
`collect_dirty_chunks()`/`collect_active_chunks()` avoid allocating, and
only when the output vector already has capacity.

The hot executor path does not allocate when passed a prebuilt `ChunkDomain`.
Policy-typed `ReadOnly` contexts enforce const page, metadata, and field span
access at compile time. Prebuilt `BlockCtx` iteration is also allocation-free,
including use of pre-reserved `BlockScratch` during chunk and tile iteration.
Scratch allocation can occur during `reserve_bytes`, but not during
`allocate<T>` when capacity is sufficient. Chunk-local tile iteration does not
materialize ranges or decode global `TileKey` values.

Boundary and local-candidate helpers only describe the current chunk. They do
not define movement legality, neighbor ordering, direction enums, halo loading,
transition providers, or cross-chunk field access. Topology and path systems
use signed local candidates plus `contains_local` to decide whether a candidate
remains inside the chunk or needs an explicit transition.

## Sparse worlds

A domain is a snapshot of chunk keys; the block layer neither loads nor pins
chunks. On a sparse world each `ChunkView` resolves its key once with the
world's checked lookup, and a key that is not resident when it is visited
stops the process with a diagnostic in every build. Evicting a chunk,
including through an `ensure_resident` call that triggers LRU eviction,
therefore expires every domain that names it: build the domain after the
residency changes and iterate it before the next. On an always-resident
world the view binds with the unchecked lookup and pays no residency check.

## Remaining TDD Differences

The historical block-kernel pipeline TDD describes a richer staged executor.
The raw block layer intentionally remains smaller than the queued execution
layer built above it:

- `BlockCtx` is a serial resolved-chunk context. Planning, phase grouping, and
  worker-pool dispatch live in queued operations and simulation rather than in
  the raw view.
- Scratch and diagnostic pointers are caller-owned and optional. The raw layer
  does not provide planner-owned arenas or cross-thread diagnostic reduction.
- Only `ReadOnly` is enforced, and only through policy-typed block
  contexts and `for_each_chunk<Policy>`. `UniquePerTile`, `UniquePerChunk`,
  and `Unsafe` still record intended write discipline without ownership checks
  in raw block iteration. Queued-operation phase planning adds the first
  conservative parallel ownership check for planned `UniquePerChunk` work.
- Direct block iteration remains serial. Planned `UniquePerChunk` operations
  can run through the production worker-pool phase executor.
- Domains are chunk-key snapshots. On a sparse world the layer does not
  manage residency: a key evicted after the snapshot fails fast rather than
  being loaded or skipped. Tile subranges are not covered.
- Field access stays on `ChunkPage` spans instead of introducing kernel
  parameter binding or generated accessors.

Residency management and tile subranges are not part of this layer. The shipped
pipeline is deliberately an inlined serial composition layer over resolved
block sources; worker ownership and phase scheduling remain in queued
operations.
