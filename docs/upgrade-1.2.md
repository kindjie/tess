---
description: >-
  Moving an application to tess 1.2, including seeded route changes,
  runtime corrections, new APIs and package discovery.
---

# Upgrade to tess 1.2

Version 1.2.0 makes no intentional source-incompatible change to the stable
API. The [compatibility snapshot](architecture/compatibility.md) retains
the 1.1.0 header classes, aggregate membership, and documented public
names. Its inventory adds `restore_occupancy_from_index`, and the stable
API adds one enumerator.

## Changes in 1.2.1

The 2026-12-22 correction lets a nonzero `PathTieBreak::seed` vary direct
weighted routes on open unit-cost floors. A blocker can send the search
to seeded A* instead of the parallel detour shortcut. Paths and counters
can change, including for queued weighted replans with a nonzero
`PathAgentReplanOptions::equal_cost_tie_seed`. Optimal cost, passability
and zero-seed behaviour are unchanged. A blocked line can now need a full
search, about 13 times the previous instructions on a 256-tile line with
one blocker.

Pin the tess version across peers when replaying routes or comparing
counters. Regenerate affected replay expectations on upgrade.

## Runtime corrections

These changes follow the [support policy for exceptional
corrections](support.md#deprecation-and-exceptional-corrections).

- When an `AutoExecTask` kernel throws, the task returns the dirty bits
  from the interrupted run on its next completed run, even if that run is
  idle. This triggers `OnDirty` tasks for writes that landed. The mask
  includes every phase that started, including the entire throwing phase,
  so it can name a bit whose write did not happen.
- `PathAgentReplanQueue::request` refuses the largest `std::size_t` index
  and returns `false`. The queue stays intact.
- `WeightedPortalSegmentCache::store` and `store_checked` leave a hand-built
  path containing a tile outside the world's shape out of the cache.
  `store_checked` reports `Completed` for this no-store case.
- A region graph build or update stops with a diagnostic if its region
  or portal count exceeds the 32-bit index limit.

## Stable API additions

- `UnitRouteStaleness::WholeWorldExactKeyOnly` limits cache hits to an exact
  start and goal. Add a case if your application switches exhaustively over
  `UnitRouteStaleness`. The default is still `WholeWorldExact`.
- `restore_occupancy_from_index` restores missing occupancy bits for indexed
  agents on resident chunks. Existing applications need no changes to use
  1.2.0.

## Packaging

Between releases, `main` identifies itself as the next development version,
as in `1.2.0-dev` after 1.1.0. An installation from such a checkout rejects
versioned `find_package` requests. Use unversioned discovery for development
checkouts, or pin a release tag and request its version as described in the
[packaging guide](packaging.md).
