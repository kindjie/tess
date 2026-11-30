# tess_pibt_movement_test

- `tess_pibt_movement_test`: pins PIBT priority inheritance, backtracking,
  occupancy, swap, determinism, and warm-allocation contracts through the real
  weighted tick driver. The 64x64, 48-agent ring gate is a load-bearing
  contrast:
  joint congestion lets settled arrivals seal a goal, while PIBT keeps the
  system moving and solves. Ranking must use the same movement class as
  planning; a terrain-only oracle strands an agent where the class-consistent
  oracle detours. Swap counters include only secured exchanges. The
  RouteAttachmentRanking tests pin exact attachment scores and the
  wall-face lure regression; the trap and the radius justification live
  in that test's own comment.
- Reattachment uses two passes within one tick so planning cannot restore
  the route result between the off-route step and the return.
- The deadlock-cap case mirrors the joint one through the PIBT tick
  driver; its two-tile corridor has no pocket, so inheritance cannot
  resolve it without a swap.
