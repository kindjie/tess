- Experimental navigation now reserves dense labels and reverse guidance at
  initialization, eliminating per-label allocations. Initialization takes
  linear work in the node limit. Label, guidance and snapshot lookups change
  from logarithmic to expected constant time with a linear worst case.
  `NavigationResult::guidance` changes type and iterates in discovery order.
  Use `guidance_at` for lookup.
