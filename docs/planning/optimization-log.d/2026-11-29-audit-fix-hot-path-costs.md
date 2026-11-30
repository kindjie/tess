## 2026-11-29 - Hot-path cost of the audit fixes

**Decision:** accept the measured costs below. Two regressions found by
the measurements were removed before merging; one small residual is
accepted without an explanation.

Method: `paired-bench.yml` dispatched in confirm mode on hosted runners,
head against the merge base, interleaved rounds on one host per run, with
suspects chosen from the benchmarks on the changed paths. Five runs; the
figures are median paired differences with the run's adjusted interval.
No ceiling or baseline was recalibrated.

Accepted:

- **Residency check in every sparse accessor.** `residency/resident_lookup`
  +0.3% and -0.0% in two runs (2 to 3 ns); the sparse resident weighted
  batch planner +0.9% to +1.4%. This is the price of stopping instead of
  indexing with an absent slot.
- **Dependency capture per chunk crossing.** Cached segments record a
  chunk when the path enters it instead of once per tile:
  `path/weighted_portal_segment_cache_room_portals_512x512` -47%, its
  batch form -3.4% to -3.8%.
- **Region graph.** Build flat; single-chunk update -0.9% and -6.0%.

Found and removed:

- **Per-dependency bounds check in dense validation.** The first fix
  checked each recorded key against the world's chunk count.
  `path/field_product_cache_hit_replay_room_portals_512x512` read +1.5%.
  Recording one past the largest key at capture and checking it once per
  call brought that to +0.1% and +0.2%.
- **Two call sites for the commit observer.** Settling an arrival before
  notifying the observer was written as two calls in the advance loops.
  `ecs/tick_raw_span_1k` read +8.4% [+8.4%, +8.6%], the 10k form +5.8%,
  `ecs/tick_entt_1k` +4.2%. With one call site: +1.9%, -1.3% and -0.2%.

Residual, accepted:

- `path/weighted_field_product_replay_open_512x512` stays +2.4% to +2.6%
  (about 200 ns on 8 µs) after the bounds-check change. The cause was not
  isolated.
- `ecs/tick_raw_span_1k` +1.9% [+1.6%, +2.3%] (about 0.5 ns per agent).
- `ecs/tick_entt_10k` read between +0.3% and +5.6% across runs, and -2.0%
  [-3.9%, -1.5%] in a control run whose head changed nothing on its path.
  That spread is this benchmark's run-to-run variation on hosted runners,
  not evidence either way.

Not measured: local quiet-machine timings, and any benchmark outside the
selected suspects other than the standing sentinel set.
