# tess_navigation_grid_test

Exercises the native regular-grid domain with asymmetric destination costs,
diagonal clearance, explicit integer cost scaling, sparse uncertainty and an
owned physical edge veto. Reverse probes must preserve the original forward
edge identity, endpoints and price. Cost overflow remains distinct from blocked
movement, including legacy compact overflow before common-unit scaling.
The boundary case pins clipped forward ordinals even for blocked candidates.
Reverse enumeration starts at the other endpoint and can have different slots.

The fixtures use different schemas and chunk shapes to prevent an accidentally
shared coordinate/index interpretation. Synthetic vetoes prove the host seam;
they do not establish swept geometry or downstream motion acceptance.

The optimized ratio guard uses the same staggered barriers as the advisory
grid benchmark. A direct or single-gap path would bypass the stable frontier.
Compare medians within one process, with warm scratch and a prepared snapshot.
Use process instructions on Apple silicon and process CPU time on Linux.
Debug iterators and sanitizer instrumentation are outside this comparison.

The instruction limit of 10× leaves 31% above the highest observed median
of 7.62×. A return to 9.4× alone could still pass. Linux reports the CPU ratio
without a threshold pending calibration. Skip the ratio when either process
counter reading is unavailable or the counter fails to advance.
