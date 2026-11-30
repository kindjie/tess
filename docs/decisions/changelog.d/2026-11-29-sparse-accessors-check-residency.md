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
