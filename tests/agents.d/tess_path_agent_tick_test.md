# tess_path_agent_tick_test

- `tess_path_agent_tick_test`: pins dirty-gated planning and retained-route
  movement through the minimal tick wrapper. Transient occupancy waits consume
  a bounded step budget without repeated searches; callers can preserve the
  legacy terminal outcome or keep a geometrically reachable agent blocked
  without inventing `NoPath`. The deterministic recovery schedule caps due
  probes, backs them off across the full `uint32_t` delay range, resets after
  progress even when the agent ends the tick blocked again, and supports
  independent concurrent owners. The exact replan queue deduplicates requests,
  safely drains an unreserved single request and redundant empty pop, preserves
  a blocked retry streak until movement proves progress, and applies only its
  deterministic per-call budget; independent queue owners also run concurrently
  under TSan. Each individual queue remains externally synchronized. Zero-step
  ticks preserve the retry budget, while boxed-in goals under the legacy policy
  eventually become terminal and stop consuming processing. Weighted drains
  can derive deterministic per-agent equal-cost tie seeds without changing the
  bounded FIFO contract. The turn fixture has a side corridor at the start
  to defeat width estimates along the axes. Requiring at least four of 64 routes
  per lane at each midpoint catches skew without pinning hash frequencies.
  With starts in index order, base 4095 makes the low seed bits match the
  tile indices. Mixing them by raw XOR used to cancel all variation. Walk
  one step per search on the simple turn to detect lane drift over time.
  The generic callback drain owns only queue and agent lifecycle. It copies
  borrowed results immediately, commits earlier FIFO entries across a later
  callback exception, leaves the throwing entry intact,
  and stays allocation-free after caller reservation. A warm clean tick must
  still advance every agent while allocating nothing and skipping path
  processing.
- The unit movement test uses a separate passability field so the shortest
  route can cross a passable zero-cost tile. The precheck test shares a
  runtime between the plain and movement ticks to check class binding.
  Scoped retry coverage holds a failed goal across unrelated goal changes,
  then opens a route with a world-dirty pass.
