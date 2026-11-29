# tess_maintenance_test

- `tess_maintenance_test`: pins scheduling, progress, concurrency, failure,
  shutdown, and allocation contracts for the experimental immediate, FIFO,
  queued-coalescing, and registered dirty-bit backends. Immediate
  self-scheduling must remain constant-stack and allocation-free. Dirty-bit
  setup publication, warm-path allocation freedom, cross-task zero-progress
  stopping, generation-safe world clearing, canonical archive equivalence,
  claimed-task retention, and concurrent producer/drain behavior are explicit
  contracts; exceptions consume only the failing request for caller-controlled
  retry.
- The claim tests repeatedly race one accepted offer with a pending query
  to observe the queue-to-running handoff. The dirty-bit case pauses the
  first callback after both tasks' bits move into one claimed word.
  The pointer hash is instantiated at both word widths at compile time on
  every host.
