## 2026-11-29 - Keep simulation state consistent across movement and recovery

- The combined unit and ECS unit ticks commit with the passability predicate
  and step policy used in the unit plan, including when the class's cost
  expression would return zero. The planner retains the original class
  identity for cache and topology precheck reuse.
- Retained-route tick drivers select scoped submissions and apply results
  using the same retry budget. Charging at result application keeps the
  final retry eligible. World-dirty passes still reconsider active goals.
  The public `NeedsOnly` pair uses route state for selection.
- A PIBT move that rejoins the next retained waypoint restores `Found`, which
  makes the route available to overlays and retained-route movement.
- A baseline replaces pending tile records using the union of the requested
  and pending masks. Every baseline chunk record covers the same mask as the
  header at collection time.
- Movement observers run after arrival accounting. A schedule task failure
  consumes the attempted tick and refunds the unattempted grant.
- Event streams retire unread inventory explicitly through `discard_all()`.
  Destruction is safe after the accountant has gone out of scope.
- A result-channel drain preserves mutable visitor dispatch and derives
  exception handling from the invocation.
