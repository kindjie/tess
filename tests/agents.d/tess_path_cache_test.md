# tess_path_cache_test

- `tess_path_cache_test`: pins portal-segment and route-cache budget,
  compaction, indexing, staleness, and statistics contracts. Allocation
  failure during store or compaction must preserve live paths and observable
  statistics for a safe retry. Route suffix lookup deliberately retains the
  pre-index first-stored-entry behavior; cap breaches invalidate the whole
  cache, but one oversized route is skipped without disturbing residents.
- The search-scratch growth case lives here because this binary links the
  allocation-failure injector. Its wall leaves one gap so the query skips the
  straight-line fast paths and reaches the node arrays. Each failure ordinal
  uses a fresh scratch and then retries on that same scratch.
- The interrupted-build case also lives here for the injector. It reserves
  the search scratch so that the later failure ordinals land in dependency
  capture, and its route crosses four chunks so that capture grows its
  storage more than once; a single-chunk route would leave an empty, already
  invalid dependency set and hide a status published too early.
- The field-scratch growth case sizes each fresh scratch for the small world
  before injecting failures into a build for the larger one, then rebuilds
  for the small world: only that order lets a stale size marker skip
  regrowth. libstdc++'s strongly exception-safe `vector::assign` hides the
  defect, so the case can fail only on a standard library that frees before
  it reallocates, such as libc++.
- `CachedAStarSuffixHitMatchesFreshCostNotTileSequence` pins what a suffix
  hit promises (cost and legality) and asserts that at least one served
  route differs in tiles from a fresh search, so identity is visibly not
  promised. That last assertion depends on the obstacle map leaving ties;
  an open grid yields no difference. It does not pin which requests differ.
- `ExactKeyOnlyServesTheRouteASearchReturns` pins the opposite promise for
  `UnitRouteStaleness::WholeWorldExactKeyOnly`: every served route equals a
  search's route tile for tile. It runs the same request sequence under the
  default mode first and requires at least one difference there. Keep that
  control: on a map without ties the key-only assertions would pass with
  the mode doing nothing.
- The interrupted-build case fails each allocation of the chunk-portal
  builder in turn. With Clang 16 through 19 on Linux, at any optimization
  level above `-O0`, one of them crashed in the C++ runtime's catch entry:
  when the copy of the best candidate's waypoints inside the selection loop
  threw, the catch handler received the candidate's score in place of the
  exception pointer. The same source passed with GCC 12 to 14, a later
  Clang, AppleClang, `-O0` and `-fno-inline`, and was clean under UBSan, so
  the evidence points at those compilers rather than the library, without
  proving it. The selection now exchanges the two waypoint buffers, which
  cannot throw. If this case crashes in the catch entry on one compiler
  only, look for a newly throwing statement in that loop first.
