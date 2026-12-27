# Changelog

Notable, release-facing changes to `tess`. The format loosely follows
[Keep a Changelog](https://keepachangelog.com/); design-level decisions
and their rationale are recorded separately in
[`docs/decisions/CHANGELOG.md`](docs/decisions/CHANGELOG.md). Releases
`0.1.0` through `0.13.0` are in
[`CHANGELOG-archive-0.x.md`](CHANGELOG-archive-0.x.md).

## [Unreleased]

## [1.2.1] - 2026-12-27

### Added

- Added [Corridor right of way](https://tess.owx.dev/demo/corridor/), an
  interactive comparison of joint movement and PIBT under three swap
  policies, with an optional passing pocket.
- Added self-checking C++ examples for parallel chunk edits and sparse
  archive restore. The congestion pricing recipe now drains scoped replans
  before movement and runs the tick that removes pricing from active routes.

### Changed

- Experimental `NavigationResult::guidance` changes type and iterates in
  discovery order. Use `guidance_at` for lookup and sort explicitly for key
  order. Index lookups now take expected constant time with a linear worst
  case. Insertion takes expected amortized constant work. A single seed or
  edge item can rehash all labels, and the final reverse pop initializes
  the whole guidance index.

### Fixed

- Weighted path searches now use nonzero tie seeds on open unit-cost
  floors and around single blockers. Seeded routes and node counts can
  change. A blocked line can now require full search (about 13× the
  previous instructions on a 256-tile line with one blocker). Zero
  retains the canonical paths and counts.

### Performance

- Checksumming world archives folds eight bytes at a time. Saving or loading
  a dense archive takes 87–91% fewer CPU cycles in the benchmarks. Archive
  bytes and checksums are unchanged.
- Orthogonal grid searches and field builds reuse the current chunk for
  neighbors inside it. In the 512×512 benchmarks, unit-cost A\* through rooms
  takes about 26% fewer cycles, weighted field builds 17% fewer and weighted
  A\* 6% fewer. Routes, costs and node counts are unchanged.
- Updating a region graph after an edit merges the rebuilt portals into the
  retained ones instead of sorting them all. Updating one chunk of a
  512×512 world takes 62% fewer cycles.
- `resolve_local_moves` no longer keeps a second sorted list of claims, so
  its cost is no longer quadratic in the number of requests.
- Experimental navigation stores labels contiguously and grows the search
  index as it discovers nodes. Short routes on large snapshots start with
  room for at most 32 labels. Reverse guidance reserves space for the
  reached labels at export.
- Experimental navigation reuses forward grid candidates and skips redundant
  clearance scans for steps without corner cells. Reverse queries retain the
  original forward edge IDs and costs.

## [1.2.0] - 2026-12-11

### Added

- `restore_occupancy_from_index<World, OccupancyTag>(world, index,
  dirty_mask)` in `tess/ecs/adapter.h` sets the occupancy field again for
  every tile the `TileOccupancyIndex` maps whose bit is clear, and returns
  the number of bits it set. A sparse world rematerializes an evicted
  chunk on a fresh page, so the chunk starts unoccupied while the index
  still maps the agents standing in it, and movement validation would
  admit a second agent onto such a tile. Until now an application had to
  set those bits itself. Call the function after the last
  `ensure_resident` that brings such a chunk back and before the next
  movement step. It skips tiles whose chunk is not resident, changes
  neither residency nor the eviction order, leaves the index unchanged,
  and does not allocate. It restores agent occupancy only; occupancy set
  from other sources is still the application's to refill. Nothing calls
  it automatically.
- `UnitRouteStaleness::WholeWorldExactKeyOnly`, a third mode for the unit
  route cache. It keeps the whole-world invalidation of `WholeWorldExact`
  and serves exact `(start, goal)` hits only, so a cached route has the
  tile sequence a search returns and does not depend on earlier requests.
  Select it through `PathRuntimeCachePolicy::unit_route_staleness` or
  `UnitRouteCache::set_staleness`. Until now a unit-cost model without
  special transitions, the kind that gets suffix hits, had that
  independence only with the cache disabled by a zero entry cap. The
  default is unchanged. A consumer that switches exhaustively over
  `UnitRouteStaleness` needs a case for the new value.

### Changed

- Between releases, `main` now identifies itself as the next development
  version (`1.2.0-dev` after 1.1.0) instead of as the last release. An
  install of a development checkout rejects versioned `find_package`
  requests, as every prerelease does; discover it unversioned or use a
  release tag.

### Fixed

- Fixed `PathAgentReplanQueue::request` accepting the largest `std::size_t`
  as an agent index, the value a "no agent" sentinel usually has. Growing
  the queue's membership flags for it wrapped to zero, emptied them, and
  then read and wrote outside them. The request is now refused and returns
  `false`, leaving the queue unchanged.
- Fixed `WeightedPortalSegmentCache` storing a hand-built path that holds a
  tile outside the world's shape. On an `AlwaysResidentWorld` the store
  could read chunk metadata out of bounds in a build without assertions.
  `store` and `store_checked` now leave such a path out of the cache, and
  `store_checked` returns `Completed` as it does for the other paths it
  does not store. Paths returned by a search are stored as before.
- A region graph build or update now stops the process with a diagnostic
  when the graph would hold more regions or portals than its 32-bit indexes
  can number, instead of wrapping the counts and indexing out of bounds.
  Reaching that limit takes more than four billion regions.
- Fixed `AutoExecTask` never reporting the dirty mask of a run that a
  throwing kernel ended, so `OnDirty` tasks were not triggered for writes
  that had landed. The task now returns the dirty bits of every phase that
  had started from its next completed run, including an idle one. That mask
  covers the whole phase that threw, so it can name a bit whose write did
  not happen.
- Fixed the Traffic Lab demo reporting ready before it had drawn its first
  frame. A page snapshot taken in that gap carried the ready marker and an
  empty readout, which made the documentation build's browser smoke check
  fail now and then. The first frame now runs before the page reports ready.

### Performance

- Joint movement admission scales better when agents arrive in spawn order
  or form long moving or blocked queues. In a one-step benchmark on an Arm
  laptop, 65,536 shuffled agents went from 819 ms to 5.94 ms. At 32,768
  agents a tail-first convoy went from 13.9 s to 1.44 ms, and a head-first
  blocked queue went from 11.5 s to 1.04 ms. On a Zen 2 Linux handheld
  under Clang 19, the same cases went from 773 ms to 16.3 ms, 15.5 s to
  3.9 ms, and 21.5 s to 2.4 ms. The gain depends on the hardware.
  Admission results, span-order tie-breaks, and observer order are
  unchanged.
- Marking a chunk dirty on an always-resident world is now forced inline.
  Clang 19 on x86-64 had left the helper behind `World::mark_dirty` out of
  line, so the dirty marks an `AutoExecTask` merges after a run each paid
  a function call and a 48-byte copy. On a Zen 2 Linux handheld a
  scheduler tick that merges 64 dirty chunks went from 2,388 ns to
  1,856 ns under Clang 19 (6.2% fewer instructions), and used 1.3% fewer
  instructions under GCC 14. Behaviour and every precondition check are
  unchanged.

### Documentation

- `ResumableWorkQueue::set_flow_accounting` now documents what destruction
  does with an attached accountant: the destructor does not call it, so the
  queue may be destroyed after the accountant, and tickets still pending
  stay outstanding in its counters. Call `clear()` first to count them
  dropped. Behaviour is unchanged; `EventStream` already documented the
  same rule.

## [1.1.0] - 2026-12-06

### Added

- Scheduled and manually dispatched Advisory analysis runs on main now
  report clang-tidy tooling failures and timeouts in a rolling GitHub issue
  and close it after a successful run.
- Added the immutable `compatibility/1.1.0` snapshot. Its stable header and
  public-name inventory equals the 1.0.0 snapshot's, and it reuses the 1.0.0
  consumer sources with archive fixtures produced by 1.1.0.
- Added experimental native graph/grid navigation composition with directed
  connections, retained exact routes, bounded query continuations and shared
  downstream-cost guidance. Existing stable grid APIs are unchanged.
- Added the `TESS_INSTALL` CMake option (default `ON`). A parent project that
  embeds tess with `add_subdirectory` or FetchContent can set it `OFF` to keep
  tess headers and package files out of its own install tree.

### Changed

- The pinned clang-format used by the Git hooks moved from 22.1.8 to 23.1.3.
  No tracked source changes formatting under the new version.
- `deck bench`, `campaign run`, and `path-campaign run` now check the shared
  device lease when an optional `steamos` command is installed.
- Require Python 3.11 or newer for repository tools and documentation,
  update Material for MkDocs to 9.8.1, and regenerate both hashed tool locks.
  C++ library and consumer requirements are unchanged.

### Fixed

- Fixed the archive fuzzer so undefined-behaviour reports fail the campaign
  instead of being logged and recovered, and added a current-format seed plus
  a `tess_world_archive_seed_check` test that fails unless at least one
  checked-in seed loads successfully.
- The benchmark ceiling checker now requires `--repetitions`. Each
  benchmark needs one iteration row per repetition index from 0 to N-1,
  each declaring N repetitions, with a finite positive judged time, one
  time unit, and neither error nor skip status in either of Google
  Benchmark's reporter forms. The gated median is recomputed from those
  rows, and a reported aggregate that disagrees with them fails. A
  passing median no longer hides a failed or fabricated repetition.
  Informational entries get the same checks. Every threshold build
  target passes `TESS_BENCHMARK_GATE_REPETITIONS`.
- The persistence save benchmark now checks the final timed save's
  archive before writing the buffer again: it must load completely and
  round-trip every field, and an untimed repeat must reproduce its bytes.
  The load benchmark checks the fields the timed loads left and an
  untimed repeat's status. Both credit throughput from verified byte
  counts. The field-cache scan benchmarks check their miss, entry and
  eviction totals after timing. None of this adds work to a timed loop.
- Paired sentinel confirmation now reports `inconclusive`, and confirm mode
  exits nonzero, when an expected sentinel is missing from either binary.
  The default set follows each sentinel's declared `binaries` in
  `bench/sentinels.json`, so a run over `tess_bench_diagnostics` no
  longer expects sentinels built only into `tess_bench`. Pass
  `--allow-unregistered` (or the dispatch workflow's `allow_unregistered`
  input) to compare revisions whose registrations differ on purpose.
  Requested suspects still fail when unavailable. A run that can compare
  nothing, or has fewer rounds than the distribution-free floor
  `1 + log2(1/alpha)`, still writes an `inconclusive` report. The
  sentinel file's `confidence` must lie strictly between 0 and 1. The
  parser refuses errored, skipped and duplicated rows. The JSON report
  keeps the per-round samples of each pass it ran, and the reproduction
  command names the binary that was compared.
- The benchmark change-point detector expects every benchmark from its
  baseline window to appear in the newest candidates. A benchmark that
  stops running is reported as missing coverage unless
  `bench/retired-benchmarks.json` lists it with a reason. With
  `--current-run-id`, which the main-push job now passes, the window
  ends at that run, and a missing or unusable artifact for it reports
  `current-missing`, which fails the advisory job. Alerts group suspects
  by the binary that timed their baselines and give one dispatch per
  binary.
- Fixed block iteration over a `SparseResidentWorld` reading or writing
  evicted chunk storage. `for_each_chunk`, `BlockCtx` and `ChunkView` now
  resolve each sparse chunk key with the world's checked lookup and stop
  with a diagnostic, in every build, when a key in the domain is not
  resident. A chunk domain is a snapshot: evicting a chunk it names,
  including through an `ensure_resident` that triggers LRU eviction,
  expires it. Always-resident worlds bind chunk views exactly as before.
- Fixed several CI gates that could pass without the evidence they report:
  hosted builds and tests now use the runner's cores (at most four), with
  sanitizer tests two at a time and the four slowest TSan cases run
  serially; the weekly property sweep fails unless each property suite has
  a runnable test in its own selection and rejects a zero budget in each;
  the dev job fails when a registered test target contributes no runnable
  CTest test; the Windows allocation-failure step fails if any suite whose
  source gates on injection support selects no test, or a test is skipped;
  long steps outside the required gate time out as failures, and the
  failure reporter no longer drops a run just because a newer one exists;
  release compatibility requires each snapshot's archive consumer source to
  name exactly the archives its manifest lists, a text check that does not
  observe a load; and the portable ZIP test selects the MSVC 14.44 toolset
  and checks for the 19.44 compiler.
- Fixed the Conan package to give CMake consumers the shipped `tess` package
  config instead of a CMakeDeps-generated one, so `tess::tess` raises a
  consumer target to C++20 and versioned `find_package(tess <version>)`
  requests follow the native release and prerelease selection rules.
- Fixed config-hook installation to use supported Git options, retain existing
  enforcement during updates, roll back partial registration after a failed
  update, and resolve runners from the active checkout.
- Fixed fetched GoogleTest and Google Benchmark configuration overwriting a
  parent project's `INSTALL_GTEST`, `gtest_force_shared_crt` and
  `BENCHMARK_ENABLE_*` cache choices when tess tests or benchmarks are enabled
  in an embedding build.
- Fixed `DistanceFieldScratch` writing through an empty node array after an
  allocation failure while growing for a larger world. A later build for a
  world of the previous size now regrows every array, for
  `build_distance_field`, `build_weighted_distance_field`,
  `build_bounded_weighted_distance_field`,
  `build_weighted_distance_field_in_box` and both distance-field product
  builders.
- Fixed `FieldProductCache` storing a product under the key of another
  world shape with the same tile, chunk and local-tile counts. The store
  entry points now reject it, as every reader already did, instead of
  keeping an entry that only ever counted as a hit.
- Region graphs discard provider landings outside the source chunk and its
  regular-step neighbors, including when tracking missing sparse topology.
- The stable maintenance header compiles on 32-bit targets. FIFO, queued
  coalescing, and dirty-bit schedulers report pending work while a drain
  holds claimed tasks.
- Invalid occupancy move sources and runtime block write policies fail
  fast with a diagnostic in every build.
- Sparse worlds cap the resident slot pool at the world's chunk count,
  even when supplied with a budget large enough for more pages.
- Runtime type identities remain distinct when the linker folds identical
  read-only data.
- Fixed config hooks breaking after a Python patch upgrade: the installer now
  records a stable interpreter path instead of resolving package-manager
  launchers into versioned directories, records a worktree venv's base
  interpreter (its `pyvenv.cfg` home or base executable for a copied venv),
  treats every worktree as part of the checkout, and refuses Python older than
  3.10.
  Existing installations keep their recorded path until the install command
  is rerun.
- Fixed fresh clones falling back to the compatibility hooks path on Git that
  supports config hooks: an empty hook list no longer fails the capability
  probe.
- The staged inventory tests now take pytest from `.venv/` (including on
  Windows) or the locked `uv` environment, and report the failing output
  instead of presuming a count mismatch.
- Fixed `PathRequestRuntime::reserve_path_nodes` leaving published results
  viewing freed storage. Growing path storage now rebinds the published
  batch, so `result()`, `try_result()` and `results()` return valid paths
  after a reserve. A `PathResult` copied before the growth, and a `results()`
  or `requests()` span borrowed before `reserve_requests` grows the batch
  arrays, must still be fetched again; the documentation now says so.
- Fixed weighted route products, portal route products and cached portal
  segments staying valid after an edit to a clearance tile of a diagonal
  step. A diagonal that crosses a chunk boundary under a corner rule now
  also depends on the chunks holding its two side tiles, so
  `weighted_route_product_path`, `weighted_portal_route_product_path` and
  segment-cache lookups stop serving a corner cut that a fresh search
  rejects. Dependency sets for such routes can hold up to two more chunks per
  chunk-crossing diagonal.
- Fixed `ContentVersionDependencies::is_valid` reading outside a world's
  chunk metadata. A dependency key the queried world does not contain now
  makes the set invalid, so reading a dense route or field product against a
  smaller world returns `NotComputed` instead of indexing out of bounds.
- Fixed weighted route and portal route products replaying `Found` against
  a world of another shape whose chunk keys and content versions happened
  to match. A product is now bound to the shape it was built for and is
  `NotComputed` against any other. Two worlds of the same shape are still
  indistinguishable to a product, so keep one product per world.
- Fixed weighted route and portal route products staying replayable after a
  build that an exception interrupted during dependency capture. The
  product's status is now published only after the whole dependency set is
  captured, so an abandoned build replays as `NotComputed` instead of
  serving a route guarded by a partial set.
- Fixed `UnitRouteCache` in `ScopedFeasible` mode reading chunk metadata
  outside a world when one cache was reused for a second, smaller world. An
  entry that recorded a chunk the queried world does not hold is now
  retired at validation.
- Fixed `WeightedPortalSegmentCache` lookups on a sparse world reading
  metadata for an evicted chunk. A cached segment now misses once a chunk it
  depends on is evicted, and keeps missing after that chunk is
  rematerialized, including when the new page reports the old content
  version.
- Fixed weighted route and portal route products reporting `cost_scale` 1
  for diagonal movement classes. Built and replayed results now report the
  resolved model's scale, matching `weighted_astar_path`. Costs were already
  in the model's ticks; callers that divided by the reported scale were
  overcharging.
- Fixed `build_weighted_portal_route_product` stitching a wrong route when
  the waypoint span viewed the `PathScratch` passed to the same call. Both
  overloads now stitch from the product's own copy of the waypoints.
- Fixed `distance_field_path` and `weighted_distance_field_path` indexing
  past the scratch when it was built for a world with different node
  arrays: another shape, the other residency policy, or a sparse world of
  another capacity. A sparse build sizes its arrays by residency capacity,
  so a dense world of the same shape could read beyond them. The readers
  now return `NotComputed`, as documented for mismatched scratch. A field
  read against another world with the same shape, residency policy and
  capacity is still accepted; the path architecture note now states what
  such a read can and cannot claim.
- Fixed distance-field scratch accepting a build that an exception
  interrupted. A flood abandoned by a throwing transition provider or a
  failed allocation now reads as `NotComputed` instead of reconstructing a
  route from tentative labels.
- Fixed `PathScratch` treating itself as sized after an allocation failure
  part-way through growing its node arrays. A retried search now sizes every
  array again instead of indexing one that never grew.
- Fixed the Release, benchmark, example and profiling build and test presets
  to name their configuration, so multi-config generators build and test the
  optimized configuration rather than their default. Every test preset now
  fails when its selection matches no tests, and the `consumer` preset sets
  `TESS_BUILD_DOCS=OFF` so a reused build tree cannot keep requiring Doxygen.
- `tools/check_workload_matrix.py` fails an empty `--registrations`
  listing. When compiled listings are given, a family rule must match a
  compiled name in their union; a source literal alone no longer
  satisfies it. Each listing that registers the thread-scaling sweep
  must itself carry every expected worker count.
- `tools/check_budgeted_artifacts.py` requires 3 probe and 5
  confirmation repetitions per capacity-search point. It recomputes each
  point's majority verdict, both band edges and the flapping count,
  rejects deadline counts above admissions and stable votes below the
  99% deadline criterion, and requires `useful_completions` wherever a
  paced wall rate is published.
- `tools/check_public_docs.py` keys declarations by namespace and by any
  trailing `requires` clause, so a documented function no longer covers
  an undocumented one with the same parameters in another namespace or
  under another constraint. A fragment header inherits the namespace
  and non-public scope it is included into, transitively. Inline
  namespaces and a header included from more than one namespace fail as
  unsupported constructs.
- `tools/assemble_changelog.py --release` validates and renders every
  output from one snapshot of the fragments, installs each output with an
  atomic replace, and only then removes fragments whose bytes still equal
  the snapshot. A fragment added or edited during the run is left in
  place and reported. If an install fails after another has succeeded,
  the command exits non-zero and names the files to restore with git
  before rerunning.
- The repository hygiene scan also rejects private-network IPv4
  addresses (10/8 only with a port, a prefix length or a URL position),
  `.lan`, `.home.arpa` and `.ts.net` hostnames, `.local` hosts in URLs,
  several further token families, macOS temporary-folder paths, and
  file URIs that carry a path. IPv6 literals are not covered.
- Benchmark trend charts break lines at missing readings, at runner
  fingerprint changes, and at every run without a usable fingerprint.
  `tools/benchmark_baseline_summary.py` names each row's metric and the
  policy behind its suggested ceiling, accepts `--thresholds-dir`,
  `--metric` and `--floor-ns`, and rejects a negative or non-finite
  `--headroom` or `--floor-ns`.
- An empty sentinel file's error message now names the file.
- The unit movement and ECS unit tick drivers now apply unit entry costs at
  commit as well as planning. A tile with zero entry cost remains traversable
  when the class predicate admits it. Planning keeps its graph and cache
  bindings to the supplied class. Use a weighted tick to block zero costs.
- Retained-route tick drivers skip exhausted or paused search retries when
  another agent requests a route. A world-dirty pass can replan blocked goals.
- PIBT restores a retained route's `Found` status when an agent rejoins its
  next waypoint, so overlays and other movement tiers can use the route.
- Render baselines cover both the requested mask and pending collected masks
  in every chunk record.
- Movement commit observers see any arrival and its flow accounting settled
  before being called, even when the observer throws.
- A throwing schedule task leaves the unattempted ticks of its frame grant
  banked for a later frame.
- `ResultChannel::drain_results` uses the exception specification of the
  visitor overload selected with mutable completion and payload arguments.
  A throwing mutable overload leaves the slot available for retry.
- Fixed out-of-bounds memory access when a `SparseResidentWorld` accessor
  was reached with a chunk that is not resident. `chunk`, `meta`, `field`,
  `field_span`, the dirty and active mask readers, `observe_dirty`, and the
  per-key `mark_*` and `clear_*` mutators checked residency only with a
  debug assertion, so a release build indexed storage with the absent-slot
  sentinel and read or wrote memory outside the page pool. They now stop
  with a diagnostic in every build. The `try_` accessors, `is_resident`,
  and `resident_ref` are unchanged and remain the way to ask. Always-resident
  worlds are unchanged.
- Fixed the EnTT and Flecs `despawn`, `park`, and `teleport` lifecycle
  intents writing occupancy and dirty metadata for an on-board agent whose
  sparse chunk had been evicted by ordinary least-recently-used pressure.
  Each intent now succeeds in that case: it updates the occupancy index,
  the entity, and the render delta, and skips the write for the absent
  chunk. A teleport, spawn, or place whose destination chunk is not
  resident is still refused without mutation.
- Fixed `SwapPolicy::PermitOnDeadlock` never admitting a swap when
  `JointMoveOptions::deadlock_ticks` exceeded
  `PathAgentTickOptions::max_blocked_retries`, which left two facing agents
  blocked forever. `tick_weighted_path_agents_with_joint_movement` and
  `tick_weighted_path_agents_with_pibt` now use the smaller of the two, so
  a pair exchanges on the tick its budget runs out, before
  `MarkUnreachable` would terminalize it. With a zero budget the policy
  admits the first mutual block, as `Permit` does. The advance helpers
  called directly still compare the counters with `deadlock_ticks` as
  given.

### Security

- Hardened documentation and benchmark-history publication: the current
  Pages workflow no longer runs on tag pushes, a dispatch resolves the tag
  to one commit that both its build and its storage-branch writer use, and
  that writer runs in the `github-pages` environment. Tags on older commits
  and direct pushes to `gh-pages` still need repository rules. Both
  publishers pass the write token only to their remote git commands instead
  of storing it in `.git/config`, benchmark history stops when its branch
  cannot be queried instead of starting a new one, and the release job
  installs Conan's dependencies from a hash-locked, wheel-only set in a
  fresh Python 3.12 environment.
- Refreshed the hashed development and documentation tool locks to a
  `2026-10-28` package-index cutoff. They now carry certifi 2026.10.23
  (GHSA-6q48-6c7w-9gw2) and urllib3 2.8.0 (GHSA-8988-9cw3-xx77,
  GHSA-vxq7-64xx-v4gw, GHSA-gh4c-6fx4-qh6g), and pytest 9.2.0. These are
  repository tooling dependencies; library headers are unchanged.

### Documentation

- The residency guide and the guide's decision chart now list the subsystems
  that compile only against `AlwaysResidentWorld`: queued operations and
  `AutoExecTask`, PIBT movement, distance-field products and
  `nearest_target`, and weighted and portal route products. Raw distance
  fields still support sparse worlds.
- `DeltaFrame` documentation now states that the record accessors, including
  `overlay_nodes()`, and `empty()` fail fast in every build once the
  collector's next `publish()`, a `reserve()`, a move, or its destruction has
  invalidated the frame; that `header` stays readable while the frame object
  lives; and that Tess performs no generation check on a span already
  extracted from a frame.
- The integration policy now names every experimental header, states that
  the stable `tess::maintenance` aliases cover the members and semantics of
  the types they name, and lists the dense-only subsystems.
- The support policy now states the deprecation and exceptional-correction
  rules for the 1.x line, and the security policy names the 1.x line.
- Determinism claims on the README, home page, and use-case page are scoped
  to one toolchain and build configuration with deterministic kernels.
- The compatibility evidence page now says what the frozen consumers
  exercise and what they do not.
- The README and home page quickstart is now the complete
  `examples/quickstart.cc` program with commands to build it from the release
  archive or a clone. Both pages gained a "when to use tess, and when not"
  section.
- The FetchContent recipe now explains that pinning a commit hash requires
  removing `GIT_SHALLOW TRUE`.
- The performance page now says which CI timing checks gate merges (none),
  which gate scheduled runs, and which ceilings are still bootstrap values;
  labels the 100-agent tick figures as warm ticks that include an agent
  reset; and describes the bare-metal campaign's process-wide CPU mask.
- `World::meta()` now documents that `content_version` and
  `topology_version` are library-owned and must never be assigned, including
  by restoring a saved `ChunkMeta`.
- The roadmap now lists what is open after 1.0, with the record that owns
  each item.
- Fixed the path architecture and pathfinding strategy comparison pages,
  which rendered the text between two `A*` mentions in italics and dropped
  both asterisks. The algorithm names are now escaped in those sources.
- Corrected the unit route cache contract. The `UnitRouteStaleness`
  comment, the pathfinding note, and the integration policy's determinism
  section said a route served under the default `WholeWorldExact` policy is
  identical to fresh recomputation. It is cost-identical and legal on the
  current world, and an exact-key hit returns the stored route, but a
  same-goal suffix hit can return a different tile sequence of the same
  cost than a fresh search would, so routes can depend on what the cache
  has seen. A consumer that needs routes independent of cache history
  (lockstep or replay across peers, save and load) disables the route
  cache by setting `PathRuntimeCachePolicy::max_route_entries` to 0.
  Behaviour is unchanged.
- Added an [upgrade guide for 1.1](docs/upgrade-1.1.md) that lists the
  corrected behaviours an application can observe when moving from 1.0.0,
  the packaging changes, and archive compatibility. The changelog sections
  for `0.1.0` through `0.13.0` moved unchanged to
  `CHANGELOG-archive-0.x.md`.

## [1.0.0] - 2026-09-14

### Added

- The generated API reference and demo pages now carry SEO metadata
  (issue #287): a build-time pass stamps each with a canonical URL, a
  page-specific description, and Open Graph tags, marks Doxygen's
  utility and index surfaces `noindex, follow` from an explicit list,
  and extends the sitemap with exactly the stamped set. The pass runs
  on every pull-request build and fails when a page falls outside the
  stamped-or-listed partition or a demo lacks a registered description,
  so new page shapes cannot ship unclassified.
- Every maintained documentation page now carries its own description
  (issue #287); thirty-one indexable pages had shared the generic site
  fallback, making search snippets and social cards interchangeable.
  A new build-time check reads the BUILT site and fails on a missing,
  duplicated, or generic description -- mkdocs falls back silently, so
  source front matter alone proves nothing about what ships, and the
  built-site check indeed caught two section index pages the source
  sweep had missed.

### Changed

- Release v1.0.0 with the stable source-compatibility contract, unchanged
  library headers from RC.1, and versioned CMake package discovery enabled.
  The checkout-based vcpkg overlay now declares version 1.0.0.

### Fixed

- Fetch the pinned CMake 3.25.3 release-floor binary from Kitware's official
  GitHub mirror after the original download returned HTTP 403. The archive's
  pinned SHA-256 and all release-floor checks are unchanged.
- Correct documentation publication so `main`, stable release lines, and exact
  release candidates receive distinct version trees while the newest stable
  release remains canonical at root URLs. Preserve path-compatible `/latest/`
  and `/dev/` redirects, normalize selector ordering, and reject stale root
  identity metadata.
- Make the distance-label steering tutorial discoverable under the common
  “flow field” term while preserving its retained-distance versus
  retained-direction distinction.
- Fixed trusted documentation republishing so exact historical tags use the
  current artifact tooling without replacing or retroactively applying checks
  to their authored documentation, examples, dependencies, or build scripts.
- Preserve an accessible name for the procedural sparse-stream tutorial frame
  after Material converts its authored title into tooltip metadata.
- Prevent nested vertical scrollbars in sidebar-constrained strategy and
  diagnostics tutorial embeds, and cover every authored iframe at that
  desktop layout in the publication browser checks.
- Served version trees are now fully isolated for retirement (issue
  #287): the Pages artifact drops each tree's `sitemap.xml`,
  `sitemap.xml.gz`, `llms.txt`, and nested `robots.txt` (storage keeps
  them); same-origin anchors localize into their own tree when the
  target exists there, with the bare-origin escape hatch and deliberate
  cross-version links preserved; a frozen release's head metadata stops
  claiming `/latest/` (including the malformed social-image URL); the
  artifact check walks every page of every tree instead of each index
  alone and cannot pass vacuously; the documentation link checker
  resolves same-origin absolute URLs instead of skipping them; and the
  two demo pages that linked absolutely to the performance page link
  relatively.

### Documentation

- Add an embedded colony composition tutorial over the existing 128×128
  native and WebAssembly model, with a compact high-DPI article presentation.
- Replaced the synthetic diagnostics demo with a colony-backed tutorial that
  captures real path, queued, timing, allocation, and lifecycle-flow evidence
  without adding a public panel API.
- Reorganize the documentation into Learn, Guides, Reference, Performance,
  and Project sections, with tutorial and reference landing pages, clearer
  example families, and a focused three-action homepage.
- Connect authored learning pages and the generated C++ API with curated
  entry points, explicit symbol links, compact API-used summaries, and
  version-relative return navigation validated in every current site build.
- Add a self-checking flow-style steering tutorial and WebAssembly example
  that derive deterministic agent steps from public distance labels.
- Add optional research and product credit wording and links to the existing
  light- and dark-background SVG logos in the README and documentation Home.
  MIT license requirements are unchanged; no navigation item is added.
- Polished the pathfinding strategy comparison by removing the scaling chart's
  residual scrollbar and adding scannable explanations of requests, distance
  fields, and flow fields.
- Added an evidence-backed C++ grid pathfinding comparison with reviewed cold
  crossover results, reproducible Apple Silicon and Steam Deck controls, and a
  bounded grid/request capacity envelope.
- Add a self-checking procedural sparse-stream tutorial and WebAssembly demo
  over a deterministic bounded 4,096×4,096 world, with a 32-page LRU budget,
  ordered camera-window residency, indeterminate-route retries, and accessible
  pause, step, and reset controls.

## [1.0.0-rc.1] - 2026-08-28

### Added

- `PathAgentFrameStats` now reports `expanded_nodes`, the total search nodes
  expanded by the completed results a processing or replan-drain call applied.
  This gives callers a deterministic work meter: planning can be budgeted by
  search effort per tick where a wall-clock budget would break replay.
- `tess::movement::OverlayCost<Base, Overlay>` prices a base cost with an
  additive overlay -- terrain plus congestion, tolls, or any other
  surcharge -- saturating at the 32-bit maximum. It is zero if and only
  if its base is zero, so an overlay can never make impassable ground
  enterable, matching the rule the transition model already applies
  where a provider's cost meets a movement class's entry cost. The
  operands are not interchangeable: the overlay's zero means "no
  surcharge", which is the one place in this vocabulary where zero is
  not the impassable sentinel.
- `PathAgentReplanQueue::contains(index)` reports whether an agent is
  currently waiting in the queue. Membership is what makes `request`
  idempotent, and exposing it lets a caller skip work that would only
  build a request certain to be refused.
  `tess::experimental::request_replans_for_route_crossings` now uses it
  to skip agents already pending: under a bounded planning budget the
  backlog persists across repricings, so this is the difference between
  rescanning the whole backlog every time and scanning only what is new.
  Queue contents, ordering, and the returned count are unchanged.
- Added `tess::experimental::request_replans_for_route_crossings`
  (`tess/experimental/path_agent_replan_selection.h`): asks the replan
  queue for exactly the agents whose remaining retained route crosses
  a caller-nominated tile, the scoped-replanning discipline that keeps
  periodic cost-field edits (congestion pricing, tolls, seasonal
  terrain) from replanning every agent. Experimental tier; contract
  pinned by direct fixtures.
- Release-mode CI now fails unless the release records are assembled:
  `assemble_changelog.py --require-released VERSION` rejects pending
  fragments in any stream, a missing released section for VERSION, and
  duplicate sections for one version, and `release-evidence` runs it
  with the dispatch's expected version. Fragment-syntax validation alone
  had reported success while 24 fragments sat unassembled beside an
  already-dated RC1 heading. Rerunning `--release` for a version that
  already has a section is also refused regardless of date, so a redate
  must fold back rather than append a second section.
- A tower demo: a six-floor tess world where floors are separated by
  solid slabs and stairwell columns are the only tiles connecting them,
  so crossing floors follows one route through three dimensions rather
  than switching between stacked maps. Closing a stairwell prices it
  rather than sealing it, so routes divert while anyone on the stairs
  can still walk out. Published beside the other browser demos, with an
  isometric 2D-canvas view and touch controls sized for a phone.

### Changed

- The congestion-pricing example keeps terrain and the congestion
  surcharge in separate fields, summed by
  `tess::movement::OverlayCost`, instead of writing prices into the
  field the movement class reads. Disarming clears the surcharge and
  leaves terrain untouched; the previous shape restored unit costs
  everywhere, which is correct only on uniformly unit terrain and
  destroys a real terrain map. Settle behaviour is unchanged: on unit
  terrain the summed cost is identical tile for tile, and the example
  reports the same arrivals and scoped replans as before.
- The pre-commit hook now runs the inventory tests when a change stages
  `examples/CMakeLists.txt`, `tests/CMakeLists.txt`, or the CI workflow.
  Those tests assert exact example and smoke counts against the CMake
  declarations, and forgetting to run them turned a one-line count into
  a red pull request twice. Other commits pay nothing: the check is a
  no-op unless a triggering file is staged.
- The path-agents example reports `re-search failed` rather than
  `repath failed`, matching the reserved vocabulary where *search* names
  graph work.
- The 1.0.0-rc.1 compatibility consumer now instantiates
  `tess::movement::OverlayCost` and checks that it adds, saturates, and
  absorbs a zero base, both on the expression and through a weighted
  search. The snapshot previously recorded only the bare name, which
  would have let an incompatible change to a newly stable type pass.
- `tess::experimental::request_replans_for_route_crossings` now begins its
  scan at the agent's next step rather than at the tile it occupies.
  Movement charges a tile's cost on entering it, so a price rise on the
  occupied tile cannot change the cost of the route that remains, and
  scanning it queued replans that could not improve anything. A route
  that revisits that tile later is still detected, at the later index.
- The weekly long-seed property sweeps and advisory coverage jobs moved
  from `ci.yml` into a `scheduled-sweeps.yml` reusable workflow that
  `ci.yml` calls, bringing `ci.yml` back under the repository's
  24,000-token per-file limit with room to edit it again.
- The tower demo's rooms are now on the route rather than decorative.
  Two of its four stairwells serve each floor, alternating as you climb,
  so an agent arriving on a floor must cross it to reach the next way
  up; previously every stairwell was passable at every level and the
  cheapest route ran straight up one shaft without ever stepping onto an
  intermediate floor. The endpoint floors gained the same structure
  outside the endpoint block itself, and walls are drawn with height so
  the room outlines are legible.

### Fixed

- The CI quality job allows 75 minutes rather than 45. The full-tree
  clang-tidy sweep runs about 28 minutes with a warm compiler cache, but
  a change to a widely included header invalidates most of that cache in
  a header-only library. Two consecutive default-branch runs were
  cancelled at the old limit after one such change, and because a
  cancelled job saves no cache, every later run began equally cold — a
  deadlock that could not clear itself.
- The compiled congestion example no longer calls global pathing-dirty
  the "~500x mistake". The retained measurement is about 84 ms against
  1.6 ms per tick, roughly 53x; the guide and the evidence summary were
  corrected earlier and the example comment was missed.
- Fix the congestion and tower documentation links so unreleased demos resolve
  inside the development documentation tree and automatically follow their
  containing version after release.
- A saturated `PathAgentState::path_index` no longer restarts a consumed
  route. `path_index` is a public field with no enforced range, and the
  five stable advance paths plus the experimental replan-selection
  helper computed `path_index + 1` before their bound check; at
  `SIZE_MAX` that wraps to zero, which compares as in range. An advance
  would step the agent onto `route[0]`, and the helper would rescan a
  route its own comment calls fully consumed.
- Corrected pre-1.0 audit findings in maintained documentation: the
  spatial-coordination page now shows the two-field `OverlayCost`
  congestion shape instead of the single-field one the guide warns
  against, the topology reference gives `OverlayCost`'s real namespace,
  header, and stable tier, and the compatibility page names archive
  format v2 rather than v1.
- Attached measurement conditions to the headline performance numbers,
  which are now remeasured at a named commit, and recorded that the
  span-query figures come from a run whose conditions were never
  recorded.
- Replaced durable "pre-1.0" wording in a shipped header and two
  architecture pages, and added a check that rejects its return once a
  1.x release exists.
- The two remaining provisional 2x entries in
  `bench/thresholds/path.json` are recalibrated to that manifest's own
  6x bootstrap convention over a fresh local arm64 median. One of them
  had been cancelling default-branch runs. Its 2x ceiling of 101,000 ns
  sat *below* the gate's own recorded CI medians, which span 68,331 to
  101,147 ns, so the gate could fail on work counters identical to a
  passing run. No benchmark regressed: the local median is 53,316 ns at
  0.32% variation, essentially unchanged from the 50,096 ns the original
  ceiling was derived from. The file's seven explicitly uncalibrated
  `BOOTSTRAP 4x` entries are unaffected and stay provisional.
- Restored canonical documentation at stable root URLs, kept `/latest/`
  compatibility redirects and resources, repaired sitemap and social-card
  URLs, and hardened Pages checks against the final uploaded artifact.
  Publication now uses a lossless FIFO turn and validates the complete tree
  before its single storage push.
- Documentation publication now applies the root `robots.txt` policy on
  the established-root path as well as the bootstrap path. The previous
  fix only ran where the root was created, so on the live tree — which
  has a publication manifest — the legacy `Disallow: /dev/` survived and
  the artifact check correctly rejected it, failing every `main`
  deployment. A root file the manifest does not own is never rewritten;
  publication fails instead.
- Documentation links now stay inside their own version tree. Absolute
  same-origin links in `docs/` published into every version, so a reader
  on the development tree who followed one silently landed on released
  content — and a link to a page that existed only in the newer tree
  returned 404 until a release caught up. A regression test rejects the
  pattern rather than the instances.
- The docs publication check refuses a root `robots.txt` that disallows
  a path. A crawler forbidden to fetch a page never reads that page's
  `noindex`, so disallowing a version tree pins whatever is already
  indexed instead of retiring it, which is the opposite of the intent.
- The published root `robots.txt` is now written by the publication tool
  rather than inherited from the released tree the root is derived from.
  The live file still carried `Disallow: /dev/` from before the version
  trees switched to `noindex, follow`, which kept crawlers from reading
  the very noindex meant to retire them.
- The pathfinding guide no longer restates A* timings that the
  performance page had already corrected; it defers to that page, which
  records the measurement conditions alongside the figures.
- The strategy-comparison timing table, whose original run's commit and
  toolchain were never recorded, is regenerated from commit `d653d813`
  on two platforms — Apple M3 Max and Steam Deck — with conditions and
  raw outputs retained. The unprovenanced ratios reproduced within
  0.2, and the ordering held on both architectures.

### Documentation

- Documented the measured anonymous-goal dispatch recipe in the spatial
  coordination architecture notes: spend exact assignment once at
  dispatch (greedy dispatch settled 47% slower on the same pools);
  continuous post-dispatch reassignment measured ~2% and is not worth
  library authority.
- Documented the validated dynamic congestion pricing caller recipe
  (bounded demand-driven cost-field pricing through versioned edits) and
  its measured boundary in the spatial coordination architecture notes.
- Documented the caller-side refresh obligation on the
  `cached_astar_path` declarations: direct adopters must run
  `UnitRouteCache::refresh_if_world_changed` after world edits, or a
  cache hit can serve the pre-edit route (found by the RC-1 downstream
  evaluation).
- The documentation site now publishes one tree per version. Released
  documentation lives at `/latest/` with a per-release archive at
  `/<major>.<minor>/`, `main` publishes to `/dev/`, and a version selector
  moves between them. Every documented link now points at `/latest/`, and
  the site root redirects there.
- Added the congestion-pricing decision guide
  (`docs/guide/congestion.md`) with a compile-checked copyable
  implementation (`examples/congestion_pricing.cc`) and a browser
  laboratory (`/demo/congestion/`) running every screened pricing
  policy live over the colony simulation with a price-heat overlay;
  the colony demo itself returns to a clean tutorial. The spatial
  coordination recipe now prescribes scoped replanning.
- Comments and maintained notes that described graph work as a "re-path"
  or a "path attempt" now say "re-search", matching the vocabulary the
  terminology guide reserves: *search* for the work, *path* for a
  returned coordinate sequence, *route* for retained planning state. The
  sweep covers the public headers, maintained architecture notes,
  examples, tests, and benchmarks; historical records keep their
  original wording, and the stable `repath*` field names are unchanged.
  Comment-only; no API, behaviour, or identifier changed.
