## 2026-12-09 - GCC 14 benchmark result barrier

The optimized GCC 14.2 build failed joint-movement lab self-checks that
passed under Clang 19. The reported denied-swap or advanced count was
wrong, while agent positions, destination occupancy and the other counts
were correct. The pattern occurred on both sides of the admission change,
with a different set of failing registrations. Direct fixture calls and
50 movement tests passed under GCC in Release.

The pinned Google Benchmark small-scalar overload uses a mutable
`+m,r` asm operand. With a member of an aggregate reassigned in a loop,
GCC scalar replacement can split the memory input and output into
different locations. The empty asm leaves the output slot unwritten,
and the self-check reads it. Disabling tree scalar replacement made
the original lab benchmarks pass.

A dependency-free reproduction is a three-word result returned by a
no-inline function. Reassign it inside a loop, put the checked field
through `asm volatile("" : "+m,r"(result.checked) : : "memory")`, then
read that field after the loop. With an expected value of 64, GCC 14.2
read 0 at `-O1`, `-O2` and `-O3`. GCC `-O0`, Clang `-O3` and
GCC `-O3 -fno-tree-sra` read 64. Passing a disposable scalar copy also
read 64.

Benchmark barriers now use copies for the 37 small scalar member
operands. The whole-suite smoke also exposed a checked pointer passed
through a mutable barrier in the stale field-product-cache benchmark
under GCC, along with locally stored counts in render-delta, scheduler
and ECS checks. Each barrier now takes a disposable copy. The checks
still read the result produced by the operation. These nine further
failures were not reduced to separate reproductions; each failed with
the lvalue and passed with the copy, which also shows the library
returned the expected value in every case.

The source check in `tests/test_workload_matrix.py` rejects the member
form only. A plain local read after its own barrier is not detected
statically; the optimized GCC one-iteration pass below is what finds it.

On a Zen 2 SteamOS handheld, the pinned SDK built the patched
`tess_bench` in Release with GCC 14.2 and Clang 19.1.7. Both runs
reported all 275 registered cases without errors, including all ten
joint-movement registrations. The smoke used `--benchmark_min_time=1x`.
Two manual-time registrations use their configured counts of 2,000
and 1,000. The registration list is unchanged. The source convention
check also passed.

The benchmark CI lanes use Clang. GCC 14 builds and tests in CI use
Debug presets, so the optimized GCC benchmark behavior fell outside
those lanes.
