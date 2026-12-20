# tess_dense_map_test

Compare a collision-heavy index against a linear vector oracle, including
swap-last erase order. Count allocations across two fills after reserve and
count hash calls to catch even an in-place rebuild. The collision hash wraps
at every power-of-two mask and crosses the end of the index.
Clearing through a full 16-bit cycle exercises generation wrap.
