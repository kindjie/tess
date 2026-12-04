---
description: >-
  Moving an application from tess 1.0.0 to 1.1.0: the corrected
  behaviours to check, the packaging changes, and archive compatibility.
---

# Upgrade to tess 1.1

Version 1.1.0 corrects memory-safety and wrong-result defects found in 1.0.0
and adds a CMake option and an experimental navigation layer. It makes no
intentional source-incompatible change to the stable API: the 1.1.0
[compatibility snapshot](architecture/compatibility.md) records the same
stable headers and documented public names as 1.0.0, and the frozen 1.0.0
consumer builds and runs unchanged against it.

Several corrections change what a running program does. They are exceptional
corrections under the [support policy](support.md#deprecation-and-exceptional-corrections):
each removes undefined behaviour or a result that contradicted the documented
contract. The sections below list the ones an application can observe. The
[changelog](https://github.com/kindjie/tess/blob/main/CHANGELOG.md) has the
complete list and the
[design changelog](https://github.com/kindjie/tess/blob/main/docs/decisions/CHANGELOG.md)
has the reasoning.

## Sparse worlds

- **Unchecked accessors stop on a chunk that is not resident.** `chunk`,
  `meta`, `field`, `field_span`, the dirty and active mask readers,
  `dirty_bounds`, `observe_dirty`, and the per-key `mark_*` and `clear_*`
  mutators of `SparseResidentWorld` used to check residency only when
  assertions were enabled (`TESS_ENABLE_ASSERTS`, on by default without
  `NDEBUG`); a build without assertions read or wrote memory outside the
  page pool. They now stop the process with a diagnostic in every build.
  Code that can hold a key or coordinate across an eviction asks first with
  `try_chunk`, `try_meta`, `try_field`, `is_resident`, or `resident_ref`,
  which are unchanged.
- **A chunk domain expires when a chunk it names is evicted.** `for_each_chunk`,
  `BlockCtx`, and `ChunkView` resolve each sparse key with the checked lookup
  and stop with a diagnostic on a key that is not resident. Build the domain
  after the last `ensure_resident` that can evict, not before it.
- **Capacity is capped at the shape's chunk count.** A byte budget large
  enough for more pages than the world has chunks no longer allocates the
  extra slots. `byte_budget()` still returns the requested budget.
- **ECS lifecycle intents accept an evicted source chunk.** The EnTT and
  Flecs `despawn`, `park`, and `teleport` intents succeed when the agent's
  chunk has been evicted, and skip the occupancy and dirty writes for the
  absent chunk. `spawn`, `place`, and a `teleport` destination in a chunk
  that is not resident are still refused without mutation. The library does
  not write an agent's occupancy bit back when its chunk is rematerialized;
  the occupancy index stays authoritative for where agents are.

Always-resident worlds are unchanged by all four.

## Path products and caches

- **A product is bound to the world shape it was built for.** Weighted
  route products, portal route products, and distance-field scratch return
  `NotComputed` when read against a world of another shape, and a field
  scratch also when the residency policy or sparse capacity differs. These
  reads previously indexed out of bounds or replayed a route from another
  world. Keep one product per world; two worlds of the same shape are still
  indistinguishable to a product.
- **Diagonal steps across a chunk boundary add dependencies.** Under a
  corner rule, a route product, portal route product, or cached portal
  segment now also depends on the chunks holding the two side tiles of such
  a step, so an edit to a clearance tile invalidates it. A dependency set
  can hold up to two more chunks per chunk-crossing diagonal; size any
  `ContentVersionDependencies::reserve` accordingly.
- **`cost_scale` reports the movement model's scale.** Weighted route and
  portal route products reported 1 for diagonal movement classes. They now
  report the resolved model's scale, as `weighted_astar_path` does. The
  costs themselves are unchanged, so a caller that combined the cost with
  the reported scale gets a different, now correct, value.
- **An interrupted build is not replayable.** A route product, portal route
  product, or distance field whose build an exception abandoned reads as
  `NotComputed` instead of serving a partial result.
- **Cached segments miss after eviction.** A `WeightedPortalSegmentCache`
  entry on a sparse world misses once a chunk it depends on is evicted, and
  keeps missing after that chunk is rematerialized.
- **Misuse that read the wrong data is now rejected.**
  `build_weighted_portal_route_product` stitches from its own copy of the
  waypoints, so a waypoint span that views the `PathScratch` passed to the
  same call no longer produces a wrong route. A `UnitRouteCache` in
  `ScopedFeasible` mode that is reused for a smaller world retires the
  entries that name chunks the world does not hold. `FieldProductCache`
  refuses to store a product built for another world shape.
- **`reserve_path_nodes` keeps published results valid.** `result()`,
  `try_result()`, and `results()` of `PathRequestRuntime` return valid paths
  after a reserve. A `PathResult` copied before the growth must still be
  fetched again.
- **The unit route cache promises cost, not tiles.** This is a documentation
  correction; behaviour is unchanged. A same-goal suffix hit can return a
  different tile sequence of the same cost than a fresh search. A consumer
  that needs routes independent of cache history sets
  `PathRuntimeCachePolicy::max_route_entries` to 0.

## Movement and simulation

- **Unit ticks commit with the class they planned with.** The unit movement
  and ECS unit tick drivers apply unit entry costs at commit as well as at
  planning. A tile with zero entry cost stays traversable when the class
  predicate admits it; use a weighted tick to block zero costs.
- **`SwapPolicy::PermitOnDeadlock` honours the retry budget.**
  `tick_weighted_path_agents_with_joint_movement` and
  `tick_weighted_path_agents_with_pibt` use the smaller of
  `JointMoveOptions::deadlock_ticks` and
  `PathAgentTickOptions::max_blocked_retries`. A facing pair whose
  `deadlock_ticks` exceeded the budget previously never swapped: it stayed
  blocked, or was made unreachable under `MarkUnreachable`. It now exchanges
  on the tick its budget runs out, before `MarkUnreachable` would apply, and
  a zero budget admits the first mutual block. The advance helpers called
  directly compare with `deadlock_ticks` as given.
- **Exhausted or paused retries wait for a world-dirty pass.** The
  retained-route tick drivers no longer search again for a blocked agent
  whose retry budget is spent, or whose tick is paused, just because
  another agent requests a route. A pass after `mark_pathing_dirty` still
  replans it. A paused tick also no longer spends the search-retry budget
  of a blocked agent that has no route.
- **PIBT restores `Found` when an agent rejoins its route.** A PIBT move
  onto the next retained waypoint makes the route available again to
  overlays and other movement tiers.
- **Commit observers run after arrival accounting.** An observer sees an
  arrival and its flow accounting already settled.
- **Render baselines cover pending masks.** Each chunk record of a
  `DeltaFrame` baseline covers the requested mask together with the masks
  already collected and pending, not the requested mask alone, and
  `collect_baseline` clears the dirty bits of that combined mask.
- **Occupancy moves stop on a wrong source in every build.** An occupancy
  move whose source lacks the expected entity was checked only with
  assertions. An invalid runtime block write policy already stopped the
  process in 1.0.0 and now prints a diagnostic first.
- **A throwing schedule task keeps its unattempted ticks.** The ticks of
  its frame grant that were not attempted stay banked for a later frame.
- **`ResultChannel::drain_results` checks the visitor overload it calls.**
  Whether a visitor counts as non-throwing now follows the overload
  selected with mutable `OpCompletion&` and `T*` arguments. A visitor whose
  `const` overload is `noexcept` but whose selected overload throws used to
  terminate the program. Now the exception propagates and the slot stays
  undrained for a retry.
- **Maintenance schedulers count claimed tasks as pending.** The FIFO,
  queued-coalescing, and dirty-bit schedulers report work as pending while a
  drain holds it.
- **Region graphs drop out-of-neighbourhood provider landings.** A
  transition provider's landing outside the source chunk and its
  regular-step neighbours is discarded when the graph is built or updated.
- **Runtime type identities stay distinct under identical-data folding.**
  A linker that folds identical read-only data could merge the identity
  tokens of two tags, which could make distinct movement classes or
  providers compare equal. Each tag now has its own writable token.

## Build and packaging

- Request the package with `find_package(tess 1.1 CONFIG REQUIRED)` to
  require these fixes. A `find_package(tess 1.0 CONFIG REQUIRED)` request
  still accepts 1.1.0.
- `TESS_INSTALL` (default `ON`) is new. A parent project that embeds tess
  with `add_subdirectory` or FetchContent can set it `OFF` to keep tess
  headers and package files out of its own install tree.
- The Conan package now gives CMake consumers the shipped `tess` package
  config, so `tess::tess` raises a consumer target to C++20 and versioned
  requests follow the native rules. A consumer that used `CMakeDeps` without
  `CMakeToolchain` must use the toolchain, or point `tess_DIR` at the
  package's `lib/cmake/tess`.
- Enabling tess tests or benchmarks in an embedding build no longer
  overwrites the parent's `INSTALL_GTEST`, `gtest_force_shared_crt`, or
  `BENCHMARK_ENABLE_*` cache choices.
- The stable maintenance header now compiles on 32-bit targets.

## Archives

Archive format v2 is unchanged. The 1.0.0-rc.1 and 1.0.0 archive fixtures
load under 1.1.0. An archive saved by 1.1.0 records 1.1.0 as its producer.

## Experimental navigation

The `tess/navigation/` headers add native graph and grid navigation
composition. They are classified experimental, so they are outside the 1.x
promise and may change or be removed in any release; see the
[navigation contract](architecture/navigation.md).
