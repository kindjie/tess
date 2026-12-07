# tess_ecs_adapter_test

- `tess_ecs_adapter_test`: pins the dependency-free ECS concepts, occupancy
  index, indexed path-agent movement, and plain-array tick pipeline. It checks
  field/index synchronization after every transition and allocation-free warm
  operation after explicit reserve.
  The sparse `RestoreOccupancy*` tests depend on a two-page budget over
  three chunks: each `ensure_resident` of a third chunk evicts the least
  recently used one, and the tests assert residency after every such
  call. `RestoreOccupancyLeavesTheEvictionOrderAlone` runs with each chunk
  as the oldest because the index visits tiles in table order. Without
  the restore call, `RestoredOccupancyKeepsAWalkerOffAnIndexedAgent`
  stops the process in `TileOccupancyIndex::move` when the walker is
  admitted, in a build with `TESS_ENABLE_ASSERTS`.
