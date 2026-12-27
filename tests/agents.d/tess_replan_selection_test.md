# tess_replan_selection_test

- The experimental scoped-replan query
  `tess::experimental::request_replans_for_route_crossings` requests
  replans only for agents whose remaining retained route crosses a
  caller-nominated tile. The consumed prefix and occupied tile do not
  count. The next step does because the agent pays on entry.
- World-free fixtures also check skipped agents (no goal, unreachable
  or no route), missing route entries, queue deduplication, ascending
  drain order by index and stopping at the first hit.
