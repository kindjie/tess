# tess_local_coordination_test

- `tess_local_coordination_test`: pins deterministic local destination claims,
  congestion summaries, rejection contracts, and allocation-free warm
  resolution. Duplicate options from one request count only once toward a
  tile's demand. `MatchesExhaustiveClaimScan` compares randomized cohorts with
  a plain scan of earlier grants, because the resolver keeps no separate claim
  list.
