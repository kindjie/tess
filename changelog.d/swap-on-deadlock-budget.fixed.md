- Fixed `SwapPolicy::PermitOnDeadlock` never admitting a swap when
  `JointMoveOptions::deadlock_ticks` exceeded
  `PathAgentTickOptions::max_blocked_retries`, which left two facing agents
  blocked forever. `tick_weighted_path_agents_with_joint_movement` and
  `tick_weighted_path_agents_with_pibt` now use the smaller of the two, so
  a pair exchanges on the tick its budget runs out, before
  `MarkUnreachable` would terminalize it. With a zero budget the policy
  admits the first mutual block, as `Permit` does. The advance helpers
  called directly still compare the counters with `deadlock_ticks` as
  given.
