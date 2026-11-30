# tess_ecs_flecs_test

- `tess_ecs_flecs_test`: pins the optional adapter against the real pinned
  Flecs release, including generation-preserving handles, lifecycle and
  world-identity enforcement, deterministic two-phase synchronization under
  table churn, and allocation-free warm ticks.
- The `SparseSim` cases pin lifecycle intents against a sparse world whose
  one-chunk budget evicts the agent's chunk: the intent must succeed, leave
  residency alone, and mark nothing in the resident chunk. An unguarded
  write at the stored tile stops the process in the sparse accessor, which
  is how these cases fail; they do not detect stray writes by themselves.
