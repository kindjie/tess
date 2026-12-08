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
