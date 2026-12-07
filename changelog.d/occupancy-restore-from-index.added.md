- `restore_occupancy_from_index<World, OccupancyTag>(world, index,
  dirty_mask)` in `tess/ecs/adapter.h` sets the occupancy field again for
  every tile the `TileOccupancyIndex` maps whose bit is clear, and returns
  the number of bits it set. A sparse world rematerializes an evicted
  chunk on a fresh page, so the chunk starts unoccupied while the index
  still maps the agents standing in it, and movement validation would
  admit a second agent onto such a tile. Until now an application had to
  set those bits itself. Call the function after the last
  `ensure_resident` that brings such a chunk back and before the next
  movement step. It skips tiles whose chunk is not resident, changes
  neither residency nor the eviction order, leaves the index unchanged,
  and does not allocate. It restores agent occupancy only; occupancy set
  from other sources is still the application's to refill. Nothing calls
  it automatically.
