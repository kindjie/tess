- The unit movement and ECS unit tick drivers now apply unit entry costs at
  commit as well as planning. A tile with zero entry cost remains traversable
  when the class predicate admits it. Planning keeps its graph and cache
  bindings to the supplied class. Use a weighted tick to block zero costs.
- Retained-route tick drivers skip exhausted or paused search retries when
  another agent requests a route. A world-dirty pass can replan blocked goals.
- PIBT restores a retained route's `Found` status when an agent rejoins its
  next waypoint, so overlays and other movement tiers can use the route.
- Render baselines cover both the requested mask and pending collected masks
  in every chunk record.
- Movement commit observers see any arrival and its flow accounting settled
  before being called, even when the observer throws.
- A throwing schedule task leaves the unattempted ticks of its frame grant
  banked for a later frame.
- `ResultChannel::drain_results` uses the exception specification of the
  visitor overload selected with mutable completion and payload arguments.
  A throwing mutable overload leaves the slot available for retry.
