# tess_sim_schedule_test

- `tess_sim_schedule_test`: pins phase ordering, tick-based cadence, dirty,
  event, manual and background triggers, disablement, exceptions, sealing, and
  warm allocation behavior. Cadences count fixed ticks rather than frames and
  stay aligned through speed changes, backlog, pause, disablement, and throws.
  A throwing callback restores consumed triggers without rolling back the
  clock. Explicitly `noexcept` tasks retain the no-throw erased signature.
  Registered resumable task adapters are non-copyable and non-movable so the
  scheduler never retains an address invalidated by relocation.
- The frame refund test covers both a capped grant with carry and an exact
  grant whose refunded seconds could otherwise round below a whole tick.
