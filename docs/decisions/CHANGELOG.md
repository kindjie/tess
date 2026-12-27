# Design Changelog

Records meaningful design changes from the original TDDs. Entries from
2026-07-28 through 2026-08-19 are in
[`CHANGELOG-archive-2026-07-29-08-19.md`](CHANGELOG-archive-2026-07-29-08-19.md);
entries from 2026-07-11 through 2026-07-28 are in
[`CHANGELOG-archive-2026-07-11-28.md`](CHANGELOG-archive-2026-07-11-28.md);
entries from 2026-07-09 through 2026-07-10 are in
[`CHANGELOG-archive-2026-07-09-10.md`](CHANGELOG-archive-2026-07-09-10.md);
older entries are in [`CHANGELOG-archive.md`](CHANGELOG-archive.md) and
[`CHANGELOG-archive-2026-06.md`](CHANGELOG-archive-2026-06.md).

## 2026-12-22 - Spread equal-cost weighted routes before heap search

Dense orthogonal searches returned the first unit-cost axis order or
parallel detour before consulting the seed. Sending every seeded query to
the heap fixed open-floor variation but concentrated traffic in one lane
on each arm of a bend and substantially increased replan work.

Keep a bounded direct attempt for nonzero seeds. Rank absolute lane
coordinates after mixing the seed with the axis. Using the current tile
index could cancel consecutive agent seeds and redraw lanes on every
replan. When both probes run clear, prefer one long run in a single lane
to avoid drifting into the goal column early. Verify every orthogonal
step for passability and unit cost to attain the Manhattan lower bound.

On failure, let seeded A* resolve the route, including competing parallel
detours. A single blocker on a 256-tile line raised the instruction count
from about 25 thousand to 326 thousand per query. Accept that cost for
seeded searches so both detour sides remain available. Leave zero-seed
shortcuts and heap ordering unchanged.

Consumers replaying seeded routes across versions may see different paths
and node counts. Optimal costs and the public API are unchanged.

## 2026-12-20 - Grow navigation indexes with the search

Ordered trees allocated on every discovery and again during reverse export.
Grid keys can be sparse and domain-qualified, so a direct array over the key
range would require a new domain contract. The experimental query now stores
entries in discovery order and indexes them by linear probing. Snapshot
attachments use contiguous rows in input order. No new dependency is needed.

For non-adversarial keys, the expected lookup cost falls from logarithmic
to constant. The worst case becomes linear in occupied entries. Keeping
indexes at most half full limits typical collisions. Reserving for the full
node limit penalized small graphs. Using the snapshot size instead still
penalized short searches on large graphs and grids. Start every query
with at most 32 labels and double the reservation up to the limit. This
avoids adding a size callback to the domain interface. Insertion takes
expected amortized constant work, but one item can rebuild the label index.

Reserve reverse guidance only at the transition to export. The final
empty pop takes linear work and keeps the retained index proportional to
the reached labels even when most of the snapshot is unreachable.

The frontier keeps its cost and location tie break. Candidate order, work
item counts and exactness are unchanged. Consumers relying on sorted
iteration of the experimental guidance field must now sort explicitly.
Use `guidance_at` for point queries.

## 2026-12-06 - Unit route cache gains a key-only mode as a staleness value

- A same-goal suffix hit can return a different tile sequence of the same
  cost than a search, so routes from the unit route cache depend on what
  the cache has seen. Suffix hits are served for unit-cost models without
  special transitions, and a consumer of such a model that needs the same
  route on every peer or after a load could only disable the cache.
  `UnitRouteStaleness::WholeWorldExactKeyOnly` keeps exact-key hits and
  gives up suffix hits.
- The opt-out is a third enumerator, not a new
  `PathRuntimeCachePolicy` member. The 1.x contract fixes the public
  data members of existing stable types and allows enumerators to be
  appended, so a member would have had to wait for 2.0. An enumerator
  also reaches every layer that already carries the policy, including the
  path-agent tick configuration, with no new plumbing.
- Folding it into the staleness enumeration costs nothing in expressible
  behaviour. Key-only serving combined with `ScopedFeasible` would not give
  history-independent routes, because a scoped entry can outlive an edit
  that changes what a search returns, so that combination has no guarantee
  a consumer could use. If 2.0 reopens the policy struct, staleness and
  suffix reuse can be separated then.
- Entries stored under the mode are not added to the suffix index, so a
  store does less work. Switching to or from the mode drops every entry,
  as every staleness switch does, which keeps the index consistent with
  the entries it covers.
- A new method on `PathRequestRuntime` was rejected: it would have been a
  second configuration channel, held on the runtime, beside the policy the
  runtime applies on every processing call.
- The default stays `WholeWorldExact`. Changing it would change which
  tiles existing consumers receive.

## 2026-12-06 - Occupancy is restored from the index by an explicit call

A `SparseResidentWorld` rematerializes an evicted chunk on a
value-initialized page, so a chunk that is evicted and rematerialized
under on-board agents comes back with clear occupancy bits while the
`TileOccupancyIndex` still maps those agents.
Movement validation reads the field, so it can admit a second agent onto
such a tile. Since 1.1 this was a documented application duty with no
library support: the index has no public iteration, so an application had
to walk its own agent store to set the bits again.

`restore_occupancy_from_index` now does that in one pass over the index.
It is a free function the application calls, not something the pipeline
does on its own.

- **Not automatic.** The world does not know the index, and
  `ensure_resident` returns only a handle. Detecting rematerialization
  inside the movement entry points would add a residency comparison to
  every call. Every sparse consumer would pay that, including one that
  keeps its agent chunks resident and never needs the repair. It would
  also change what an existing call does. An explicit call costs nothing
  when it is not made.
- **Whole index, not one chunk.** The table is keyed by tile hash and has
  no per-chunk structure, so restoring one chunk scans the same slots as
  restoring all of them. One entry point that covers every resident chunk
  is the cheaper call after a batch of `ensure_resident` calls.
- **Only clear bits are written.** A set bit may belong to a non-agent
  source the index never sees, and the function has no reason to touch
  it. The return value is the number of bits written, which is also the
  number of dirty marks when a mask is given.
- **No public iteration over the index.** The visit order follows the
  table layout, which depends on capacity and history. Exposing it would
  invite simulation results that depend on that order. The function
  reaches the slots through a `detail` access type; the order cannot
  affect its result, because setting bits commutes.
- **Agent occupancy only.** The library can restore the bits of indexed
  agents because the index holds the authoritative copy. Occupancy an
  application sets from other sources shares the field but has no copy in
  the library, so it is the application's to refill, like the page's
  other fields.

The function works on an always-resident world too, where it only repairs
bits the application cleared itself.

## 2026-12-06 - Frozen ECS and simulation consumer outside the 1.1.0 snapshot

- The 1.1.0 compatibility snapshot reuses the 1.0.0 consumer, which reaches
  no ECS or simulation header. A supplementary consumer for that surface,
  written against the 1.1.0 stable headers and verified against the
  `v1.1.0` tag, now lives at
  `tests/frozen_consumers/1.1.0/ecs_sim_consumer.cc`.
- It sits outside `compatibility/1.1.0/` because released snapshot
  directories are compared byte-for-byte with their tags. Adding the file
  there would fail that check, and weakening the check would remove the
  guarantee that a snapshot is what was released.
- It is built and run in the ordinary dev test tree rather than in the
  release compatibility job, so every pull request compiles it against the
  current headers with the project's warning flags. A source break in the
  ECS or simulation layer then fails the pull request that causes it, not
  the release run months later.
- A dev-tree test is editable like any other, which a compatibility fixture
  must not be. The manifest's per-file SHA-256, checked by the existing
  snapshot checker on every pull request, makes an edit a visible checker
  failure rather than a quiet fix. The same checker requires stable-only
  includes, so the consumer cannot drift onto surface 1.x does not promise,
  and requires the manifest to list exactly the files present, so an
  unlisted helper cannot escape the checksum. A tag comparison was not used
  because the consumer was written after its tag.
- Its runtime checks assert only documented contracts: statuses and
  enumerators for specific inputs, refusal without mutation, arrival on a
  clear route, index synchronization, delta-frame chain and applicability
  rules, declared defaults, constexpr arithmetic, and cheap relations that
  follow from documented field meanings. Statistics, accounting totals,
  schedule counts, coalescing totals, route lengths, intermediate positions,
  and version numbers are read through structured bindings but never
  compared with a constant. An early draft pinned several such values from
  observed output; a frozen file that pins incidental values would turn an
  allowed change into a false compatibility failure, so they were removed
  before the file was frozen.
- The one legitimate change is a deliberate, recorded 1.x behaviour
  correction that contradicts an assertion. The file is not edited in place
  to pass: a successor replaces it in the same pull request as the
  correction, changing only that assertion so the successor still passes
  against the original tag, and the manifest checksum is updated. A
  design-decision fragment names the assertion, the correction, and why the
  correction is within the support policy.
- The next minor snapshot's consumer should absorb this coverage, so the
  supplement does not become a permanent second mechanism.

## 2026-12-06 - Long CI run blocks live in tools/ci_* scripts

- `.github/workflows/ci.yml` and `tests/test_git_hooks.py` had reached the
  24,000-token file limit. Ten long `run:` blocks moved verbatim into
  `tools/ci_*.sh` scripts, and one Python heredoc into
  `tools/ci_write_release_evidence.py`. Job ids, names, `needs`, `if`
  conditions, matrices, triggers, permissions, step names and step order
  are unchanged, and each step keeps its `env:` in the workflow.
- The scripts use plain `set -e`, which is what GitHub's default shell
  (`bash -e`) applied to the inline blocks, rather than the repository's
  usual `set -euo pipefail`. Under pipefail the change-point download
  could fail when `head -60` closes its pipe early. The benchmark-history
  publication keeps the `set -euo pipefail` its block already had.
- Workflow-contract tests read a moved block through the step that runs
  it, so the same assertions apply to the script. The failure reporter
  stays inline: it runs no repository code and has no checkout. Composite
  actions and reusable workflows were not used, because reusable
  workflows change check names and a local action needs a checkout first.
- `tests/test_git_hooks.py` was split by topic into four modules that
  share `tests/git_hooks_test_support.py`. Its autouse Git-isolation
  fixture applies only to modules that import it by name.

## 2026-12-06 - Harden four audit findings at their existing boundaries

These exceptional corrections remove undefined behaviour or restore
documented behaviour. They keep the existing APIs and error channels.

- `PathAgentReplanQueue::request` refuses the largest `std::size_t` index.
  Adding one to size its membership flags wrapped to zero and the subsequent
  access was out of bounds. No agent span can contain that index, so the
  guard belongs on the growth path. The call returns `false` and leaves the
  queue intact.
- `WeightedPortalSegmentCache` checks path tiles against the world shape
  before capturing dependencies. A hand-built path can name a tile whose
  chunk metadata a dense world would read out of bounds. Checking at the
  cache boundary keeps the existing capacity precheck and no-store result.
  Neither store entry point inserts the path. An out-of-shape refusal from
  `store_checked` reports `Completed`, like its other no-store cases.
- Region graphs retain their 32-bit index representation and sentinel. A
  64-bit running total and one count check after the offset loop keep the
  offset loop simple and prevent the adjacency arrays from using wrapped
  counts. Building or updating a graph beyond the 32-bit region or portal
  limit stops the process with a diagnostic.
- A throwing `AutoExecTask` kernel still propagates its exception, and the
  world records landed writes immediately. A run that throws cannot return
  its dirty mask to the schedule. The task therefore retains the dirty bits
  of started phases and returns them once, from its next completed run,
  including an idle one. This keeps the schedule interface intact and wakes
  `OnDirty` tasks for landed writes. The whole throwing phase is included
  because the task cannot know which of its callbacks ran, so an `OnDirty`
  task may wake for a write that did not happen.

`ResumableWorkQueue` destruction was documented and pinned by a test.
Retiring pending tickets from the destructor would dereference a caller-owned
accountant that may already have been destroyed, the same lifetime problem
identified for `EventStream`. Destruction leaves pending tickets outstanding
in the accountant. A caller that wants them counted as dropped calls `clear()`
while the accountant is alive.

## 2026-12-03 - Release 1.1.0 from main without a release candidate

- The audit corrections ship as 1.1.0 cut from `main`. `main` also carries
  the `TESS_INSTALL` option and the experimental navigation headers, so a
  release cut from it is a minor release. A maintenance branch off `v1.0.0`
  carrying only the corrections was not created: nothing requires the
  corrections without the additions, and a second release line would need
  its own protection and release path.
- No release candidate or observation window precedes it. That process was
  written for 1.0. The stable header and public-name inventory equals
  1.0.0's, the support policy says versioning must not preserve a known
  memory-safety defect, and exact-SHA release mode still gates the tag.
- The behaviour the corrections change is collected in a 1.1 upgrade guide,
  which is the migration guidance the exceptional-correction rule requires.
- The release-facing changelog keeps `1.0.0-rc.1` and later. Earlier
  sections moved unchanged to an archive file so the changelog stays under
  the 24,000-token file limit after assembly.

## 2026-12-03 - Main carries a development version between releases

- After 1.0.0, `main` kept declaring version 1.0.0 while it gained
  unreleased fixes and experimental headers, so a build from `main`
  produced a `version.h` and package that claimed to be the release with
  different contents. `main` now moves to `<next minor>.0-dev` once a
  release tag exists.
- The `dev` prerelease label was chosen over a bare next version. A bare
  `x.y.0` would require a compatibility snapshot for an unreleased minor
  version, and a bare patch bump would predict the kind of the next release.
  The label also makes an install of `main` reject versioned
  `find_package` requests, which is the existing prerelease rule.
- The cost is that the README and the packaging guide on `main` describe the
  development checkout. The stable site is built from the release tag and
  keeps the release wording.

## 2026-11-29 - Cap the deadlock threshold at the retry budget

- `SwapPolicy::PermitOnDeadlock` gates on `blocked_retries`, which the tick
  drivers stop counting at `max_blocked_retries`. The joint and PIBT tick
  drivers now gate on the smaller of `deadlock_ticks` and that budget,
  computed once per tick, so the per-agent check stays one compare.
- A separate deadlock streak was rejected: `PathAgentState` is a public
  aggregate whose members are fixed in 1.x, `JointMoveScratch` documents
  that it carries no per-agent state between calls, and the lifecycle
  helpers that reset `blocked_retries` cannot reach either object.
- An agent that has exhausted its budget while blocked counts as deadlock
  evidence. A zero budget therefore admits the first mutual block, as
  `Permit` does. The advance helpers called directly keep comparing the
  caller-maintained counters with `deadlock_ticks` unchanged.

## 2026-11-29 - Restore the deprecation and exceptional-correction rules

- The support policy shipped with 1.0.0 without the deprecation and
  exceptional-correction rules the 1.0 stabilization design specified. They
  are restored verbatim: a stable API may be deprecated in a 1.x minor
  release, removal waits for the next major version, and deprecation notes
  name the replacement and the earliest major release that may remove it.
  Security fixes, removal of undefined behavior, and corrections to behavior
  that contradicts the documented contract may break compatibility through
  an exceptional change that needs a decision-log entry, migration guidance,
  and the smallest practical break.
- No deprecation mechanism (attribute macro or warning policy) was chosen;
  that remains open.
- The stable `tess::maintenance` aliases are documented as covering the
  members and semantics of the types they name, wherever those types are
  defined. Only the `tess::experimental::maintenance` spelling is outside the
  1.x promise.

## 2026-11-29 - Sparse accessors check residency in every build

- The sparse world's unchecked accessors index fixed storage by resident
  slot, and a chunk that is not resident has no slot. Residency was a
  debug-only assertion, which left each caller responsible for re-checking
  any key or coordinate it held across an eviction; a caller that missed
  one corrupted memory in a release build. The check now lives in the
  accessors: one shared slot lookup stops the process with a diagnostic
  when the chunk is absent. The cost is one compare and a never-taken
  branch on the slot the lookup already returned, with the diagnostic out
  of line. Always-resident worlds have no such state and are unchanged.
- This is a contract correction, not a new recoverable error. The accessors
  stay `noexcept` and unchecked in the sense that they offer no recovery;
  `try_chunk`, `try_meta`, `try_field`, `is_resident`, and `resident_ref`
  remain the way to ask. Coordinate bounds on `resolve` and `field` remain
  a debug assertion.
- Eviction under an on-board ECS agent is ordinary sparse behaviour, so the
  EnTT and Flecs lifecycle intents treat it as a defined state rather than
  a precondition. Releasing a tile (`despawn`, `park`, the source of
  `teleport`) succeeds when the agent's chunk is gone and skips the
  occupancy write and dirty mark, since the claim ended with the page.
  Claiming a tile (`spawn`, `place`, the destination of `teleport`) is
  refused without mutation when the chunk is not resident: an intent never
  materializes a chunk, because doing so could evict another one, possibly
  the one the caller is about to use.
- The library does not write an agent's occupancy bit back when its chunk
  is rematerialized. The occupancy index stays authoritative for where
  agents are; the field mirror is guaranteed only for chunks that stayed
  resident.

## 2026-11-29 - Keep simulation state consistent across movement and recovery

- The combined unit and ECS unit ticks commit with the passability predicate
  and step policy used in the unit plan, including when the class's cost
  expression would return zero. The planner retains the original class
  identity for cache and topology precheck reuse.
- Retained-route tick drivers select scoped submissions and apply results
  using the same retry budget. Charging at result application keeps the
  final retry eligible. World-dirty passes still reconsider active goals.
  The public `NeedsOnly` pair uses route state for selection.
- A PIBT move that rejoins the next retained waypoint restores `Found`, which
  makes the route available to overlays and retained-route movement.
- A baseline replaces pending tile records using the union of the requested
  and pending masks. Every baseline chunk record covers the same mask as the
  header at collection time.
- Movement observers run after arrival accounting. A schedule task failure
  consumes the attempted tick and refunds the unattempted grant.
- Event streams retire unread inventory explicitly through `discard_all()`.
  Destruction is safe after the accountant has gone out of scope.
- A result-channel drain preserves mutable visitor dispatch and derives
  exception handling from the invocation.

## 2026-11-29 - Suffix reuse stays; the route cache promises cost, not tiles

- The unit route cache answers a request whose start lies on a stored
  same-goal route with that route's tail. The tail is optimal, so the
  served route has the cost a fresh search would find and every step is
  legal. It is not always the tile sequence a fresh search from that start
  would return: several routes share the optimal cost, the stored one was
  chosen by a search from another start, and A* breaks ties by its own
  expansion order. The documentation promised identity; the code never
  delivered it on a map with obstacles.
- Suffix reuse stays. It is a measured speed-up for agents converging on a
  shared goal, and the route it serves is as good as the fresh one by every
  measure the planner optimizes. Removing it, or re-searching to confirm
  identity, would give up the reuse to preserve a property most consumers
  do not need.
- The contract is corrected instead. A cached unit route is cost-identical
  to recomputation and legal on the current world; an exact-key hit returns
  the stored route; a suffix hit can return a different tile sequence of
  the same cost, so routes can depend on what the cache has seen.
- A consumer that needs routes independent of cache history (lockstep or
  replay across peers, save and load) sets
  `PathRuntimeCachePolicy::max_route_entries` to 0. A zero cap stores
  nothing, and lowering the cap drops existing entries before the next
  lookup, so no request is served from a stored route. No separate
  suffix-reuse switch was added: it would be new configuration for a need
  the existing cap already meets.

## 2026-11-29 - Path products validate what a replay reads

- Segment caching stays available on sparse worlds and is made correct
  there, instead of being constrained to dense worlds at compile time. The
  class view of `WeightedPortalSegmentCache` has always accepted any world
  type, so a static restriction would stop existing sparse callers from
  compiling within the 1.x line. `ContentVersionDependencies` now records a
  residency generation beside each sparse dependency and validates through
  the checked metadata lookups. Rematerialization restarts a chunk's content
  version, so the version alone cannot identify a page; the generation can.
  Dense validation gains one bounds compare per call: the set records one
  past its largest key at capture, so a world that lacks any recorded key
  is rejected before the walk and the walk itself stays unchecked. Sparse
  validation keeps its single directory probe per dependency and adds one
  generation compare. The generations live in a parallel vector that stays
  empty for dense captures, so each dependency set grows by one vector
  header and one integer, and dense captures allocate nothing more.
- Route, portal-route and cached-segment dependencies follow the path: each
  chunk the path enters, plus the clearance chunks of a diagonal step only
  where that step crosses a chunk boundary, because a diagonal inside one
  chunk reads both side tiles from that chunk. The clearance tiles come from
  the candidate enumeration the search itself uses, so the capture cannot
  drift from the model. The field-product collector's whole-neighborhood
  rule was not reused as written: it marks a per-chunk `seen` array sized to
  the world and would invalidate a route on edits to chunks it only passes
  beside. Deduplication remains the existing newest-first scan of the
  dependency list, bounded by chunk crossings times distinct chunks.
- A distance-field scratch is bound to the node layout and node-array
  size it was built with, not to a world object or to world content. The
  layout is the shape together with the residency policy: a dense world
  indexes labels by tile key and a sparse world by resident slot. The size
  is checked separately because the shape does not decide it; a sparse
  world sizes its arrays by residency capacity, so a dense world of the
  same shape would otherwise index past a sparse build. The readers pay
  one identity compare and one size compare per read. Binding to the
  world's address would reject a legitimate read after a world is moved or
  copied, and binding to content would need a per-read scan of content
  versions, so neither was added. A field read after an edit, or against
  another world with the same shape, residency policy and capacity, is
  therefore still descended as it stands. Every step is checked against
  the queried world, which keeps a `Found` route legal and its cost true,
  but the route may not be the shortest and an unreached start can report
  a `NoPath` that is false for the queried world. The architecture note
  states that hazard and no longer says such scratch makes no reachability
  claim.
- Route and portal products carry a shape identity beside their
  dependencies. Chunk keys and content versions do not identify a shape:
  untouched worlds agree on every version and a small world's keys exist
  in a larger one. One compare per replay rejects another shape. The same
  compare was not extended to world identity, for the reason given for
  scratch fields.
- Product builders publish their status after dependency capture returns,
  including for failure results. Capture allocates, and a status published
  first would leave a replayable product guarded by a partial dependency
  set if that allocation failed.
- `UnitRouteCache` scoped validation uses the checked metadata lookup and
  retires an entry whose recorded chunk the queried world does not hold.
  One cache per world remains the documented use; the change only makes
  the misuse fail safely.
- A field build becomes readable at one point, when it publishes its final
  status. The readers already tested that flag, so a build abandoned by an
  exception is rejected without a new check on the read path.
- `PathRequestRuntime::reserve_path_nodes` rebinds the published batch
  after growth rather than documenting reserve as invalidating it. Hosts
  size the next frame's reserve from the current statistics before they
  finish consuming results, and the rebinding pass is linear in the result
  count and runs only when storage actually moves.
- `PathScratch` uses one of its four parallel arrays as the readiness
  marker, emptied before growth and sized last. This keeps the per-query
  check at the single size compare it already was.

## 2026-11-29 - Foundation runtime contracts

- Region-graph builds and incremental updates discard out-of-neighborhood
  provider transitions during derivation. The same rule governs sparse
  missing-topology flags. Adjacency construction fails fast if a stored
  portal endpoint has no valid region index.
- FIFO, queued coalescing, and dirty-bit drains publish claimed tasks.
  Pending observations include those tasks until each completes, throws,
  or returns to pending storage.
- Occupancy moves fail fast when the source lacks the expected non-null
  entity. Destination preconditions use debug assertions. Runtime block
  dispatch fails fast for invalid write policies and incompatible views.
- Sparse capacity is bounded by the shape's chunk count. The requested
  byte budget remains available through `byte_budget()`.
- Type identity uses a writable, constant-initialized byte per tag so
  linkers can fold read-only data without merging the tokens.

## 2026-11-29 - CI gates prove the evidence they report

- Hosted jobs build and test at the runner's logical core count, capped at
  four and read on the runner, because private-repository runners have two.
  Sanitizer test steps run two tests at a time until a hosted run has
  measured their memory and timing in parallel. The four cases that used 60
  per cent or more of their timeout when run alone under TSan are marked
  `RUN_SERIAL` rather than given longer timeouts. This keeps parallel load
  off the slowest cases; it does not rule out timing flakes elsewhere.
- An optimized GCC Release job runs as an advisory tier first. It joins the
  required gate only after it has a stable record, like other new tiers.
- Every test preset fails when it selects no tests, and an inventory check
  compares the registered test targets with the runnable tests CTest
  discovered, because a catalogue that mirrors CMake cannot see a target
  that runs nothing. Gates that run a filtered selection check that
  selection for each suite they depend on.
- Long steps in jobs outside the required gate time out a few minutes
  before their job does, so a hang arrives at the failure reporter as a
  failure. The reporter treats a run as superseded only when GitHub
  annotated its cancelled jobs as concurrency cancellations, not merely
  because a newer run exists.
- The current Pages workflow does not run on tag pushes. A dispatch from
  `main` resolves the tag to one commit that both the build and the branch
  writer use, and the writer runs in the Pages environment, so that
  environment's branch rule applies to this workflow's write as well as the
  deployment. A tag on an older commit still runs that commit's workflow,
  and a direct push can still update `gh-pages`; only repository rules
  close those paths.
- Conan consumers load the shipped native CMake config, which is the only
  definition that carries the C++20 usage requirement and the version rules.

## 2026-11-29 - Block iteration checks sparse residency per chunk

- The block layer keeps compiling against sparse worlds; restricting it to
  always-resident worlds at compile time would break code that builds
  today. Each `ChunkView` instead resolves a sparse key once with the
  world's checked lookup and fails fast with a diagnostic, in every build,
  on a key that is not resident. That is one compare per chunk and nothing
  per tile; an always-resident world binds with the unchecked lookup.
- A chunk domain is a snapshot of keys. Evicting a chunk it names expires
  it, and iterating it afterwards stops the process rather than loading or
  skipping the chunk, so a stale domain cannot silently change a kernel's
  result.

## 2026-11-29 - Benchmark evidence fails closed on incomplete input

- Paired confirmation treats an expected sentinel missing from either
  side as `inconclusive`, not a pass. Expected means declared for the
  compared binary in `bench/sentinels.json`; a test derives each
  declaration from the bench build's source lists.
  `--allow-unregistered` is the explicit opt-in for revisions whose
  registrations differ.
- Paired runs set a floor on rounds from one rule. With n independent
  rounds from a continuous distribution, the sample range covers the
  median with probability 1 - 2^(1-n), so a two-sided level 1 - alpha
  needs n >= 1 + log2(1/alpha), with alpha taken after the Bonferroni
  adjustment in confirm mode. That gives 6 rounds for one comparison at
  95%, 10 for the fourteen shipped sentinels and 12 at the 64-suspect
  cap. Fewer rounds produce an `inconclusive` report. The floor is a
  necessary condition for any distribution-free interval at that level;
  the bootstrap percentile interval reported inside it remains a
  heuristic estimate, not a coverage guarantee.
- Ceiling checks recompute the gated aggregate from validated raw
  repetitions (distinct indices, the declared count, measurement status)
  rather than trusting the reported aggregate, because Google Benchmark
  computes aggregates only over successful runs.
- The change-point expected set is the union of baseline and candidate
  names. Intentional removals are declared in
  `bench/retired-benchmarks.json`, with a reason, rather than inferred
  from absence. The window is anchored to the triggering run.
- Changelog assembly keeps no state between runs. It renders every output
  from one snapshot, installs each with an atomic replace, and removes
  only fragments whose bytes still equal the snapshot. A failure after
  the first install names the replaced files for restoration with git,
  rather than resuming from a journal that could consume an entry it
  never installed.
- Benchmark correctness checks run after timing, so the timed work, its
  history and its ceilings do not change. Where a check cannot observe a
  timed iteration directly, the benchmark states why its untimed repeat
  stands for it. The 128-entry cache benchmark's totals confirm the fill
  state and eviction count, not occupancy at every timed scan.

## 2026-10-08 - Native composition uses retained immutable snapshots

- Chose an additive experimental indexed-domain interface and exact forward or
  reverse Dijkstra. Native grids remain implicit; graph edges retain identity.
- Conservative snapshot identity invalidates all optimality claims when any
  policy, content, topology or residency input changes. Physical interpretation
  and execution remain caller-owned.
- Existing push-style providers cannot ensure bounded high-degree work. Initial
  grid composition accepts regular movement and host edge vetoes; explicit
  graph edges represent other transitions. No consumer implementation namespace
  specialization is required.
- Hierarchical acceleration is deferred until measured against the exact
  baseline; downstream-cost shared guidance remains functional scope.

## 2026-09-14 - Preserve RC.1 observation for unchanged library headers

- Accepted: for v1.0.0 only, retain the observation window of the published
  RC.1 despite later demo and tooling changes. The entire `include/` tree is
  unchanged between RC.1 and the preparation base. The current adoption
  evidence is sufficient without waiting for a complete downstream product.
- Required: recheck header continuity on the final GA commit, rerun release
  mode on the same RC SHA after observation, and validate the exact GA SHA.
  This decision does not waive any platform, package, fuzzing, or publication
  gate and does not change the default policy for future releases.
- Retained: MIT licensing. README and documentation Home request optional
  acknowledgment or logo credit in research and products, with suggested
  pathfinding wording and existing SVG assets. No new navigation entry or
  mandatory attribution condition is introduced.

## 2026-08-29 - Publish exact candidates and name the development tree `main`

This supersedes the 2026-08-21 policy that published development documentation
at `/dev/` and skipped prerelease tags, while preserving the 2026-08-26 decision
that the newest stable documentation remains canonical at root URLs.

Main pushes publish a mutable, non-indexed `/main/` tree titled `main
(unreleased)`. `/dev/` remains as a path-preserving HTML redirect tree with its
legacy non-HTML assets retained. Stable tags continue to replace their
`/<major>.<minor>/` release line and move the root only when they are the newest
stable version. RC tags publish immutable exact SemVer trees without moving the
root or `/latest/`.

The selector orders the newest stable release first, then unsuperseded RCs,
`main`, and older stable lines. Superseded RCs are hidden rather than deleted,
so immutable URLs survive both a newer candidate and GA. Manual republishing is
allowed only from the trusted `main` workflow and checks out the exact requested
tag as documentation source; current workflow tooling retains publication
authority.

GitHub Pages remains a static host. `/latest/` and `/dev/` therefore use tested
meta-refresh and JavaScript redirects rather than claiming unavailable HTTP 301
semantics. An edge service remains deferred until a separate requirement
justifies its operational cost.

## 2026-08-26 - Restore stable documentation at root URLs

The canonical documentation returns to stable root paths such as `/guide/`
and `/performance/`. This supersedes the 2026-08-21 decision to make
`/latest/` canonical. Search engines retained and served the established root
URLs after that migration, while those URLs returned 404; the version prefix
also produced a malformed social-image URL and moved the only sitemap away
from its established location.

The publication keeps mike for `/dev/` and immutable `/<major>.<minor>/`
archives. A small deterministic assembly step copies the complete verified
stable build to the root. `/latest/` HTML becomes an immediate exact redirect
to the corresponding root page, while its non-HTML files remain available for
old demo and asset URLs. Version trees receive `noindex, follow` only in the
served Pages artifact; the storage copies remain unchanged. The root sitemap
contains canonical root URLs only.

The assembler owns only paths recorded in a storage-branch manifest and fails
closed on an unowned collision. The first deployment can bootstrap from the
existing `latest` copy; subsequent development deployments preserve the root,
and stable releases replace it from the same complete artifact already checked
for links and browser behavior. The one-time bootstrap recognizes the exact
legacy root `robots.txt` written by the previous workflow, while rejecting any
operator-modified collision. A tested FIFO turn orders active non-PR attempts
by their actual start time, including reruns, and queries only active API
states. This avoids GitHub concurrency's one-pending replacement behavior
without polling an ever-growing history, while serializing storage and Pages
artifact updates. The complete served tree is checked before its single
persistent push.

A GCP edge remains deferred. Direct GitHub Pages is the smaller, portable
solution for canonical URLs and ordinary static documentation. An edge layer
becomes justified only if a separately designed threaded WebAssembly feature
needs cross-origin isolation headers or another requirement GitHub Pages
cannot express.

## 2026-08-26 - Congestion findings productize as guide, lab, and one experimental primitive

The congestion-accounting stream (issue #269, six pre-registered
amendment rounds, 28 arms) productizes on three decisions, reviewed by
two independent design agents and chosen by the maintainer:

**Policies stay out of the library.** No pricing policy becomes
library API at any tier: the exploratory evidence is screening-scale,
policy outputs are trajectory-sensitive (a compatibility hazard under
the 1.x promise), and the caller-recipe boundary the v1.0 synthesis
drew remains correct. The recipes ship as a decision-guide page
(`docs/guide/congestion.md`, tier-labelled), a compile-checked
copyable example (`examples/congestion_pricing.cc`, snippet-synced
into the guide), and a browser laboratory
(`examples/web_congestion/`) that wraps the colony tutorial's
simulation through its native seam -- the colony demo itself reverts
to a clean tutorial, and every pricing experiment now lives in the
lab, which the future supported-population matrix will drive as its
exact code path.

**One primitive enters the experimental tier**:
`tess::experimental::request_replans_for_route_crossings`
(`include/tess/experimental/path_agent_replan_selection.h`) -- the
scoped-replanning query behind the stream's largest measured effect
(the recorded case: ~84 ms to ~1.6 ms per tick, about 53x, against
the global-replan protocol). It
grants no authority a caller lacks (it only asks the existing replan
queue), its contract is pinned by direct fixtures, and one contract
detail (whether the scan includes the agent's current tile) is
deliberately left settleable before any stable promotion. This
narrowly supersedes the "no new library authority" entry for
plumbing only; every policy decision remains caller-side.

**The maintained recipe's replanning instruction is corrected**: the
architecture note now prescribes scoped replanning with the global
mark as the historical supported-coverage protocol, ending the
divergence between the documented recipe and the measured best
practice.

## 2026-08-26 - Congestion pricing stays out of the library API

A parameterized congestion-signal type — named immutable configurations
over four axes, defaults set to the best screened values — was designed
and reviewed by two independent agents with opposite mandates. Both
found the same defects, and the design is declined at current evidence.
See [the TDD](../tdd/congestion-pricing-api.md).

The deciding defect is that the laboratory carries two incompatible
definitions of a stalled agent: the snapshot family counts an agent
stalled when its position is unchanged since the previous repricing,
while the escalation family counts consecutive ticks unmoved. A config
space with one "stalled" axis cannot express both, so a preset named
for an escalation arm would not reproduce the result it cites — fatal
for a design whose premise is that the formula is the contract and the
formula was measured.

Two further defects: every screened world is unit terrain, so the price
cap is denominated in units no experiment varied; and the `decay`
memory has a fixed point at 1 under integer division, so its active set
can only grow, which is incompatible with sparse price application.

Profiling also showed a signal abstraction would abstract the cheap
part. Applying prices is proportional to tiles written and dominates
uncongested workloads; selecting who replans is proportional to total
remaining route length and dominates congested ones. Signal computation
is already cheap.

Two structural findings are retained independently of any API. Prices
belong in a separate field summed with terrain rather than written over
the field the planner reads — the shipped recipe is safe only on
uniform terrain, and this is now recorded in the guide as a hazard.
And `TileKey<Shape>` already packs chunk and local identity, so
ordering by it gives chunk-major traversal for a future sparse price
map.

The decision changes when one settled stall definition has been
re-screened across both families and the candidate optima have
supported-population coverage on two platforms.

## 2026-08-24 - Phase 2 prototype queue closed: no new library authority

The v0.13-to-v1.0 execution plan's bounded prototype queue (P1-P6,
C0-C6, X1-X3) is fully dispositioned; the ledger with limitations and
reconsideration conditions is `docs/planning/evidence/v1.0/README.md`.
Every rejection and retention is evidence-backed under pre-registered
gates, with review-driven corrections registered before their reruns.

The decision this closes: v1.0 ships with NO new pathfinding, movement,
or execution authority from this stream. What the stream produced
instead -- three permanent regression/oracle suites (C0 substrate, C3
reciprocal-conflict fixtures, C4 escalation gates), two documented
caller recipes (C2 dispatch, C5 congestion pricing at full demo
coverage on both platforms), and one proven-but-unpromoted mechanism
(C4, arming declined on trajectory-divergence evidence) -- binds any
successor: the pinned gates are the bar a future candidate must
consciously flip, and the recorded calibration rules (symmetric
counters, per-op-cost-weighted feasibility bars, the
platform-existential rejection rule) govern how such a candidate is
screened.

## 2026-08-24 - Platform-existential rejection is the recorded rule

The execution plan's cross-hardware section said "a performance-only
rejection is not final until both platforms run" while its own decision
rule rejects when EITHER platform materially regresses -- so a
confirmed material regression on one platform is decision-complete and
the second leg cannot change the verdict. The P4 and P5
pre-registrations declared this refinement before their data
("platform-existential rule"), their reviews accepted it, and the
screens applied it; P3 applied it as a recorded post-data deviation
derived from its pre-registered accept bar, noted on its issue. A
pre-RC audit flagged the surviving contradiction
in the plan text; this decision records the reconciliation instead of
leaving the letter and the practice in conflict: acceptance always
requires both platforms; a rejection is settled by one CONFIRMED
material regression (A/A-calibrated thresholds plus the paired tool's
confirmation rerun) on either platform. Records must continue to state
explicitly when a second leg was skipped under this rule.

## 2026-08-24 - Authority-boundary dispositions (PR X2)

The execution plan reserved one record for capability boundaries the
prototype queue deliberately did not cross, so their absence from v1.0
reads as a decision rather than an omission. Recorded without
speculative implementation:

**Clearance and radius products remain post-1.0.** Capability-specific
topology (per-radius passability, clearance-aware transitions) changes
what a cached field product means, what invalidates it, and what a
movement class is: every consumer of `(chunk_key, content_version)`
dependencies would need a per-capability axis, and the movement-class
algebra would need per-capability composition rules. Nothing in the
v1.0 consumer surface requires it, and the cost lands on the cache and
invalidation contracts that stabilized in v0.12-v0.13.

**Theta\* (any-angle smoothing) stays deferred.** It requires
line-of-sight primitives, a smoothing contract over returned routes,
route-validity semantics under smoothing (what "contiguous face steps"
becomes), and timing evidence -- none of which exist as contracts. The
P-queue's screens also showed the incumbent's fast paths already serve
axis-aligned and detour geometry cheaply; an any-angle surface is a new
public contract, not an optimization.

**Fixed-horizon WHCA remains superseded by the conflict-local gate.**
C3 built the reciprocal-conflict fixtures and proved the production
tier's three failure classes; C4 Phase A resolved all three with
completion-planning escalation bounded by component, never by horizon
-- the queued-yields fixture exists precisely because bounded-horizon
candidates hide exactly that failure mode. The C3 pins and C4's merged
harness are the standing gate any temporal-planning candidate must
pass. That gate is a policy boundary, not an impossibility proof: the
retained evidence rules out candidates that plan only over the
immediately live conflict (the seal forms outside their window), and
C4 tested its completion planner, not every fixed-horizon design -- a
horizon long enough to cover the fixture (oracle-optimal settle is 15
ticks) or a receding-horizon variant remains untested and would be
judged by the same pins.

**Movement-tier planning authority was evaluated and declined on
evidence.** C4's two-phase structure separated mechanism from authority
grant; Phase A's substrate measurement (2 of 61 residual seeds worsen
one agent under trajectory divergence, against an aggregate
improvement) decided against always-on arming, so no public planning
authority ships in v1.0. The promotion blockers are recorded in the C4
evidence: bounded trajectory divergence (or an explicit quality-delta
contract) and incremental reachability for seal prediction.

**The execution-delay harness (X1) was dispositioned without a run**
on harness-scope grounds -- an existing authority boundary, recorded
in its own fragment (2026-08-22) and the synthesis ledger; it is
listed here because the plan carries X1 into this record.

## 2026-08-23 - Movement-tier planning authority declined after Phase A evidence

PR C4's two-phase structure separated building the conflict-local
escalation mechanism (Phase A, harness-level, issue #253) from granting
the movement tier planning authority through a public API (Phase B).
Phase A's evidence decided Phase B: the mechanism resolves every
motivating reciprocal-conflict class within the pre-registered bound
and is strictly inert wherever the production tier succeeds, but
per-agent non-worsening fails on 2 of 61 residual substrate seeds --
locally exact interventions still diverge global trajectories -- so
always-on arming was declined and no public authority is granted. The
production movement tier is unchanged; the C3 regression pins that
document its reciprocal-conflict failures remain in force. Any future
promotion starts from the two recorded blockers: bounding trajectory
divergence (or replacing Pareto safety with an accepted quality-delta
contract) and replacing per-tick reachability probes with incremental
reachability.

## 2026-08-22 - Movement experiments share one fixture substrate

The v0.13-to-v1.0 execution plan's movement stream named five fixture
families — warehouse, ring, colony, random, adversarial — as if they were
existing infrastructure. They were not in the tree. `warehouse` and
`adversarial` appeared in no source file, the PIBT tier's in-repo evidence was
one pinned ring seed with a test-local breadth-first helper, and the screening
harness that produced that tier's gate evidence lived outside the repository
and no longer exists, as its own study records under limitations.

Three queued experiments name those families: the PIBT hindrance tie-break,
the reciprocal-conflict screen, and the execution-delay harness. Each could
have narrowed itself to whatever happened to exist, but three separately
narrowed fixture sets produce three results that cannot be compared, which is
the one thing a serialized stream exists to prevent.

The substrate is therefore built once, before any arm exists, and the plan
gains a preceding PR. Four decisions inside it are load-bearing:

Seeds are a closed formula over a trial index with pre-registered trial
counts, not a curated list. A list would prove commit order rather than
knowledge order, since the same author controls when the fixtures land and
could have run an arm privately first. A formula leaves no per-seed freedom,
and any later exclusion must be recorded with its cause.

Every option that can censor a result is owned by the fixture rather than the
experiment. `SwapPolicy` changes what "no mover could succeed" means. The knob
that can manufacture seals outright is `blocked_exhaustion_policy`: under
`MarkUnreachable` an exhausted agent settles, and a settled agent can cut
another agent's goal off. It is pinned to `RemainBlocked` rather than
inherited, so exhaustion never settles anyone. Under that policy
`max_blocked_retries` still matters, because exhaustion stops an agent
replanning, so it is pinned large as well.

A fourth option turned out to belong in the same category and was missed at
first. Settling changes passability for the movement class, so retained routes
crossing a newly settled tile go stale, and a stale-routed agent parks rather
than replanning. Left unhandled, the harness manufactured its own deadlocks:
354 of 960 agents on the ring family classified as wedged, on the lattice
where this tier's own pinned regression solves the entire population. The
substrate therefore invalidates routes on every settled-set change, and that
choice is fixture-owned for the same reason the others are. A regression test
pins the ring family at zero wedges.

Runs terminate on a no-progress fixpoint, with the tick cap demoted to a
safety bound. Classifying at a cap is invalid because the terminal set grows
monotonically and is final only at quiescence; under a shared cap an agent
still making progress would be recorded as a mover failure when in fact the
experiment stopped, which biases residual counts against slower arms.

Classification carries five categories rather than the three the prior
evidence used. A live mutual wedge is invisible to a reachability test under
the terminal set — neither wedged agent is terminal, so both read as ordinary
residuals — and that category is precisely the deadlock signal the
execution-delay harness needs. A goal tile held by a terminal agent is an
assignment failure that fungible-goal work would fix by reassignment, and is
kept separate from a corridor seal, which no reassignment helps.

Two claims made while drafting are recorded as withdrawn rather than dropped.
Reusing the ring lattice shares the terrain but does not make results
numerically comparable to the pinned ring regression, which ranks with
per-agent exact breadth-first tables rather than the route-attachment oracle
the substrate pins. And the pinned ring seed does not demonstrate neutrality:
it was selected because it discriminates one movement tier from another. It
remains admissible for the hindrance axis only because it was not selected on
hindrance.

The congestion revalidation experiment is explicitly not a consumer. Its
terminal-classification requirement is judged by the web_colony demo's own
recovery classifier, whose vocabulary is distinct and stays distinct.

## 2026-08-22 - Execution-delay harness dispositioned without a run

The v0.13-to-v1.0 queue listed a private harness that would inject delayed and
uncertain action completion, compare three execution models, and decide whether
a new execution contract was justified. It is closed without being built.

Two findings closed it, and both are about what the harness could measure
rather than about the idea being uninteresting.

The library does not assume same-tick completion in any way a caller is bound
by. Occupancy and reservation are caller-owned world fields, and both movement
tiers treat an externally set occupancy bit as an immovable do-not-enter, so a
caller that wants to animate a move across several ticks already has the
primitive: commit, then hold the tiles. That recipe uses only documented
fields. The execution layer is already the caller's, on the same boundary the
earlier local-movement study drew for assignment.

The one capability an in-tier mechanism could add is suppressing same-tick
chain admission into a held origin. Both tiers admit a follower into a vacated
origin inside the advance call and expose no option to prevent it, while a
harness can only re-mark occupancy after the call returns. The arm representing
held tiles is therefore permanently one tick more permissive than the model it
names. That bias is not neutral: it points toward "held tiles cost little",
which is the conclusion the experiment would have reported.

A second defect made the intended comparison empty. The movement tier
reconsiders every active agent every pass, so an agent blocked on a held tile
already retries and is admitted on the first tick after release. An explicit
dependency-edge arm would have differed from a held-tile arm only in whether
the harness applied releases before or after the advance call — a loop-ordering
convention rather than a mechanism. A flat result would have confirmed the
pre-registered expectation without testing it, which is the failure mode the
screening study named when it warned that an exact zero across variants is a
wiring defect until instrumentation proves otherwise.

Related and worth recording: permanent deadlock cannot be caused by held tiles,
because at a fixpoint nothing is in flight and no tiles are held. The category
the harness was built to populate is structurally near-empty.

The pre-RC gate is a recorded disposition rather than a forced production
change, and this is one. Reconsider if a tier option ever suppresses chain
admission into a designated tile, or if a consumer reports a real failure under
the commit-at-decision recipe.

## 2026-08-21 - Publish versioned documentation trees

- Adopted mike for versioned documentation. The site publishes `/latest/`,
  a per-release `/<major>.<minor>/` archive, and `/dev/` from `main`, with
  Material's version selector reading mike's `versions.json`. Before this,
  one site was continuously deployed from `main` while describing itself as
  the current release, so development changes were presented as released
  documentation.
- Rejected keeping released documentation at flat root paths with only a
  `/dev/` prefix added. mike cannot serve real content from the site root —
  every option either nests content under a version or emits a redirect — so
  that layout would have required a bespoke two-tree build rather than the
  supported tool. The migration cost was one-time and internal: 51 documented
  links moved under `/latest/`, and no published release note contained one.
- Aliases are copies rather than mike's default symlinks. GitHub Pages does
  not serve symlinked directories, and `latest` is where every documented
  link resolves, so a symlink alias would return 404 for the entire released
  site.
- The generated API reference and WebAssembly demos are staged inside `docs/`
  before deploy. mike runs mkdocs itself and has no prebuilt-directory mode,
  so content that must appear inside a version tree has to be somewhere
  mkdocs copies; both remain generated and gitignored.
- `gh-pages` is storage rather than the served branch. The workflow commits
  each version tree there and then uploads the whole branch as the Pages
  artifact, so the Pages source stays GitHub Actions and the custom domain
  keeps working from repository settings. Serving the branch directly would
  have required a repository settings change and a tracked `CNAME`, and would
  have broken the site if the two were not switched together.
- The initial `0.13` tree was bootstrapped from the adoption branch rather
  than the `v0.13.0` tag, because dispatching against the tag would run the
  tag's workflow, which has no publish job. Its site content differs from the
  tag only by documents the site excludes and by the link migration itself.
  From the next release onward, a tag push publishes exactly the tagged
  content.
- Only the publish job carries a write token, and its checkout does not
  persist credentials; it authorizes its own remote commands instead. The
  build job that runs the container and browser steps stays read-only.

## 2026-08-21 - Scope discrepancy experiments and name the RC-1 evaluation

- Recorded a discrepancy-aware allocation experiment program outside the
  pre-1.0 prototype queue. It does not gate `v1.0.0`, adds nothing to the
  bounded queue, and yields to the execution plan whenever the two contend
  for serialized controlled-hardware time. Its ordering is set by feasibility
  against this codebase and the available machines rather than by the order
  its source proposed.
- Demoted accumulated discrepancy from success criterion to diagnostic.
  A policy that minimizes a quantity cannot be judged primarily on that
  quantity; the same rule now applies to balance for a partitioner and to hit
  rate for a cache policy. Primary endpoints must be independent of the
  mechanism under test, and every accepted result carries a wrong-signal
  control.
- Required an offline counterfactual replay over retained artifacts before
  any selection-policy implementation. Where the incumbent order already
  shows tight staleness and deadline distributions, the program is discarded
  without new runtime machinery.
- Classified multi-domain server hardware as a best-effort target, secondary
  before 1.0 and open to promotion after it. It sits outside the
  cross-hardware decision rule, gains no calibrated gate or support-policy
  commitment, carries single-platform evidence labelled as such, and may
  neither pessimize nor destabilize the two supported platforms. Determinism
  is not relaxed for it.
- Deferred device-placement experiments because no operation currently has
  both a CPU and a GPU implementation between which placement could be a
  runtime choice. The reason is the empty operation set, not the memory
  architecture of the available machines.
- Recorded that the RC-1 downstream evaluation will use a co-developed
  reference consumer rather than an independent one, that the relationship
  belongs in the evidence so the result is not mistaken for independent
  validation, and that findings only an unfamiliar reader can produce fall
  outside its reach. The gate is judged on coverage of the listed surfaces,
  which currently omit pathfinding and path invalidation.

## 2026-08-21 - Sequence central package registries around 1.0

- Deferred a curated vcpkg port until general availability. vcpkg's maintainer
  guide admits a project to the curated registry only once it has a release at
  least six months old, six months of active public development, or equivalent
  demonstrated maturity. This repository's first release published
  2026-07-18, so the earliest qualifying date is around 2027-01-18, which is
  close to the projected GA window. This reinforces rather than changes the
  standing decision that the in-tree overlay stays checkout-based through GA.
- Recorded a naming risk to settle before that port is authored. vcpkg's
  distinctive-name policy treats short, common-word names that do not lead to
  the project in a search engine as ambiguous, and its documented remedy is an
  owner prefix. `tess` is short, is a common given name, and collides with an
  established OCR project's usual abbreviation, so expect a rename request.
- Selected Conan Center as the near-term registry. Its documented requirements
  cover recipe quality only, with no maturity or popularity gate, and it
  accepts new recipes continuously, including header-only C++20 libraries.
- Fixed the shape a central Conan recipe must take, so it is not mistaken for
  a move of the in-tree one. A registry recipe downloads the tagged source
  archive through `conandata.yml` rather than exporting a checkout; deletes
  the installed CMake package files so the registry's own generator supplies
  them; and points `url` at the registry with `homepage` at this project. The
  in-tree `conanfile.py` stays exactly as it is, because release CI packages
  the checkout under test. The two recipes are separate artifacts.
- Established that registries hash the tag's source archive rather than a
  release's portable-headers assets, which deliberately carry no build files.
  A future release may attach a deterministic source archive so a registry can
  hash a published asset instead; a published release cannot be amended to add
  one after the fact.
- Validated a candidate Conan Center recipe against the `v0.13.0` tag archive
  on 2026-08-21, including a package build and its test package. It is held
  pending a submission decision and is not part of this repository.
- Noted the submission sequence Conan Center requires: an issue before the
  pull request, a signed contributor agreement, a branch named for the
  package, one recipe per pull request, and only the released version in the
  initial submission.

## 2026-08-20 - Graduate maintenance with immediate execution

- Graduated the documented task, budget, metrics, opaque handle, explicit
  result, structural backend, registered scheduler, immediate execution, and
  external dense-and-sparse chunk adapter spellings under
  `tess::maintenance`. The stable adapter defaults to immediate execution.
- Kept FIFO, queued-coalescing, dirty-bit, and the virtual scheduler under
  `tess::experimental`. M3 was flat without a material regression, but the
  Steam Deck dirty-bit result materially regressed the immediate guardrail in
  budgeted, flush, and 256- and 1,024-task scaling workloads; the 4,096-task
  cell was inconclusive. The portable decision rule therefore rejects
  dirty-bit graduation even though its correctness gates passed.
- Made graduation a source-level facade over the exact measured task,
  scheduler, and adapter types. No implementation or adapter body, MNT-3
  campaign configuration, build flag, benchmark, or fixture changed, and the
  stable default names the same immediate specialization measured by the
  campaign. The generic paired-sentinel source-map update is CI metadata, not
  an MNT-3 input. The retained M3 and Steam Deck evidence therefore remains
  representative.
- Preserved the compile-time structural customization boundary and callback
  exception semantics. The stable contract does not include a virtual ABI,
  object layout, mixed Tess versions, cross-DSO identity, or experimental
  backend behavior.
- This supersedes the historical maintenance TDD's expectation that a
  coalescing backend would graduate with the public contract. Portable
  evidence selects synchronous immediate execution while leaving deferred
  backend work open to later experimentation.
- This also supersedes the v1-stabilization TDD's requirement that a stable
  aggregate never transitively include an experimental header. The alias-only
  facade must see the measured implementation declarations; it therefore
  makes experimental maintenance spellings reachable through the explicit
  `tess/maintenance.h` aggregate. The compatibility umbrella `tess/tess.h`
  deliberately excludes maintenance, and the support contract grants
  stability only to the documented `tess::maintenance` names and semantics.

## Template

```md
## YYYY-MM-DD - Title

- Changed:
- Reason:
- Affected docs:
- Affected code:
```
