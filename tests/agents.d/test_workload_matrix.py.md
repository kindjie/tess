# test_workload_matrix.py

- `tests/test_workload_matrix.py`: pins the workload catalog's exactly-one-rule
  classification, dimensions, vocabulary, selector retirement, universe
  sources, and fail-closed diagnostics. Dimension tokens in a benchmark name
  must agree with the generated cell; partial captures and contradictory
  defaults fail. Dead rules, stale overrides, and selectors that now match a
  measured cell must be retired rather than silently accumulating.
- With compiled listings, each listing must name something, only compiled
  names count toward a rule matching (a source literal is still
  classified but cannot stand in for an empty binary), and each listing
  that registers the thread-scaling sweep must itself carry every worker
  count and workload `tools/thread_scaling_report.py` expects; a grid
  split across two listings fails.
- The source convention check rejects direct member lvalues in
  `DoNotOptimize` across benchmark sources and shared headers. The GCC 14
  workaround passes the scalar as a temporary.
