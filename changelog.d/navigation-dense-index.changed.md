- Experimental `NavigationResult::guidance` changes type and iterates in
  discovery order. Use `guidance_at` for lookup and sort explicitly for key
  order. Index lookups now take expected constant time with a linear worst
  case. Insertion takes expected amortized constant work. A single seed or
  edge item can rehash all labels, and the final reverse pop initializes
  the whole guidance index.
