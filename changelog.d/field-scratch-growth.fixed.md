- Fixed `DistanceFieldScratch` writing through an empty node array after an
  allocation failure while growing for a larger world. A later build for a
  world of the previous size now regrows every array, for
  `build_distance_field`, `build_weighted_distance_field`,
  `build_bounded_weighted_distance_field`,
  `build_weighted_distance_field_in_box` and both distance-field product
  builders.
- Fixed `ContentVersionDependencies::reserve` not covering the residency
  generations a sparse capture records, so a reserved capture on a sparse
  world no longer allocates.
- Fixed `FieldProductCache` storing a product under the key of another
  world shape with the same tile, chunk and local-tile counts. The store
  entry points now reject it, as every reader already did, instead of
  keeping an entry that only ever counted as a hit.
