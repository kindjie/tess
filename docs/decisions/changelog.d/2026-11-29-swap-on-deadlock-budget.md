## 2026-11-29 - Cap the deadlock threshold at the retry budget

- `SwapPolicy::PermitOnDeadlock` gates on `blocked_retries`, which the tick
  drivers stop counting at `max_blocked_retries`. The joint and PIBT tick
  drivers now gate on the smaller of `deadlock_ticks` and that budget,
  computed once per tick, so the per-agent check stays one compare.
- A separate deadlock streak was rejected: `PathAgentState` is a public
  aggregate whose members are fixed in 1.x, `JointMoveScratch` documents
  that it carries no per-agent state between calls, and the lifecycle
  helpers that reset `blocked_retries` cannot reach either object.
- An agent that has exhausted its budget while blocked counts as deadlock
  evidence. A zero budget therefore admits the first mutual block, as
  `Permit` does. The advance helpers called directly keep comparing the
  caller-maintained counters with `deadlock_ticks` unchanged.
