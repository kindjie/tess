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
