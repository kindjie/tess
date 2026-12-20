# tess_navigation_grid_test

Exercises the native regular-grid domain with asymmetric destination costs,
diagonal clearance, explicit integer cost scaling, sparse uncertainty and an
owned physical edge veto. Reverse probes must preserve the original forward
edge identity, endpoints and price. Cost overflow remains distinct from blocked
movement, including legacy compact overflow before common-unit scaling.

The fixtures use different schemas and chunk shapes to prevent an accidentally
shared coordinate/index interpretation. Synthetic vetoes prove the host seam;
they do not establish swept geometry or downstream motion acceptance.

The optimized ratio guard uses the same staggered barriers as the advisory
grid benchmark. A direct or single-gap path would bypass the stable frontier.
Compare medians within one process, with warm scratch and a prepared snapshot.
Use process instructions on Apple silicon and process CPU time on Linux.
Debug iterators and sanitizer instrumentation are outside this comparison.

The instruction limit of 11.5× leaves about 26% above the observed 9.11×
and catches the previous 13.51×. The Linux CPU limit of 21× is deliberately
looser because memory stalls, allocator costs and clock precision vary.
It targets large regressions against a prior roughly 27× elapsed-time gap.
This is a provisional cross-platform guard, not a calibrated timing ceiling.
