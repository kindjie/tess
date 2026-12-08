- `ResumableWorkQueue::set_flow_accounting` now documents what destruction
  does with an attached accountant: the destructor does not call it, so the
  queue may be destroyed after the accountant, and tickets still pending
  stay outstanding in its counters. Call `clear()` first to count them
  dropped. Behaviour is unchanged; `EventStream` already documented the
  same rule.
