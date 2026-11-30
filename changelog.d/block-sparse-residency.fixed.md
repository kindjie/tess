- Fixed block iteration over a `SparseResidentWorld` reading or writing
  evicted chunk storage. `for_each_chunk`, `BlockCtx` and `ChunkView` now
  resolve each sparse chunk key with the world's checked lookup and stop
  with a diagnostic, in every build, when a key in the domain is not
  resident. A chunk domain is a snapshot: evicting a chunk it names,
  including through an `ensure_resident` that triggers LRU eviction,
  expires it. Always-resident worlds bind chunk views exactly as before.
