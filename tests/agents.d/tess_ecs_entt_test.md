# tess_ecs_entt_test

- `tess_ecs_entt_test` (built only with `TESS_ENABLE_ENTT`; links real EnTT at
  the pinned SHA): pins adapter handles, lifecycle, goals, determinism,
  synchronization, failure atomicity, and allocation-free warm operation.
  Every tick runs both per-entity agreement and the exhaustive all-tiles
  occupancy biconditional. Create/destroy churn deliberately changes pool
  packing while `AgentId`-ordered outcomes and statistics remain identical.
  The terminal-lifecycle fixture explicitly selects the compatibility
  exhaustion policy; honest retry exhaustion remains the library default.
- The `SparseSim` cases pin lifecycle intents against a sparse world whose
  one-chunk budget evicts the agent's chunk: the intent must succeed, leave
  residency alone, and mark nothing in the resident chunk. An unguarded
  write at the stored tile stops the process in the sparse accessor, which
  is how these cases fail; they do not detect stray writes by themselves.
