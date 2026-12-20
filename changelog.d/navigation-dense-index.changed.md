- Experimental `NavigationResult::guidance` changes type and iterates in
  discovery order. Use `guidance_at` for lookup and sort explicitly for key
  order. Index lookups now take expected constant time with a linear worst
  case. Initialization and the final reverse pop can each initialize a
  whole index. With unknown domain sizes, one search item can also rehash
  all labels.
