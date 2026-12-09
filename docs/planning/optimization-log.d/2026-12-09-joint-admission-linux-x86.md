## 2026-12-09 - Joint movement admission on Linux x86-64

The four standalone workloads from the 2026-12-06 joint-admission
scaling experiment ran on a Zen 2 handheld under SteamOS. The SDK
supplied Clang 19.1.7 and GCC 14.2. The probe used
`-std=c++20 -O2 -DNDEBUG`. Each comparison used `40471f39` before and
`47b7b398` after. The benchmark builds used the same post-change fixture
source on both sides.

All 24 probe comparisons were faster after the change. The handheld
speedup was smaller than the published Mac speedup in every probe cell.
For 65,536 shuffled agents, Clang measured about 47× on the handheld
and 138× on the Mac. At 32,768 agents, the handheld still reduced
convoy and blocked-queue steps from tens of seconds to a few milliseconds.

Times are median milliseconds per step. Ratios are pre/post.

| Workload | Agents | Clang 19 pre → post (ratio) | GCC 14 pre → post (ratio) | Mac ratio |
| --- | ---: | ---: | ---: | ---: |
| Scattered, shuffled | 1,024 | 0.3512 → 0.1143 (3.07×) | 0.2933 → 0.0902 (3.25×) | 9.00× |
| Scattered, shuffled | 8,192 | 17.7244 → 1.2859 (13.78×) | 13.3536 → 1.0580 (12.62×) | 25.46× |
| Scattered, shuffled | 65,536 | 773.3308 → 16.2853 (47.49×) | 823.5504 → 18.1076 (45.48×) | 137.77× |
| Scattered, key order | 1,024 | 0.0564 → 0.0349 (1.62×) | 0.0611 → 0.0505 (1.21×) | 2.07× |
| Scattered, key order | 8,192 | 0.7715 → 0.4277 (1.80×) | 0.8334 → 0.5924 (1.41×) | 3.56× |
| Scattered, key order | 65,536 | 20.3453 → 7.2407 (2.81×) | 19.3564 → 8.6478 (2.24×) | 9.28× |
| Moving convoy, tail first | 1,024 | 14.0929 → 0.1303 (108.16×) | 9.4706 → 0.0941 (100.64×) | 243.92× |
| Moving convoy, tail first | 8,192 | 818.5398 → 1.1420 (716.76×) | 1396.9116 → 0.7980 (1750.52×) | 2275.74× |
| Moving convoy, tail first | 32,768 | 15489.8457 → 3.8791 (3993.15×) | 23636.4963 → 3.8964 (6066.24×) | 9656.42× |
| Blocked queue, head first | 1,024 | 14.7980 → 0.0538 (275.06×) | 10.0337 → 0.0699 (143.54×) | 277.83× |
| Blocked queue, head first | 8,192 | 1185.6762 → 0.4974 (2383.75×) | 1454.5091 → 0.6176 (2355.10×) | 2541.07× |
| Blocked queue, head first | 32,768 | 21536.1521 → 2.4010 (8969.66×) | 24053.3574 → 2.7993 (8592.63×) | 11107.69× |

Fitting log time against log agent count at the three measured sizes
gives the following time multiplier per doubling. The shuffled, convoy
and blocked workloads still move from roughly 4× toward 2× under both
compilers. The already ordered workload starts closer to linear.

| Workload | Clang 19 pre → post | GCC 14 pre → post | Mac pre → post at same sizes |
| --- | ---: | ---: | ---: |
| Scattered, shuffled | 3.61× → 2.29× | 3.76× → 2.42× | 3.92× → 2.49× |
| Scattered, key order | 2.67× → 2.43× | 2.61× → 2.36× | 2.80× → 2.18× |
| Moving convoy, tail first | 4.04× → 1.98× | 4.82× → 2.10× | 4.49× → 2.15× |
| Blocked queue, head first | 4.29× → 2.13× | 4.78× → 2.09× | 4.46× → 2.13× |

The lab comparison used seven interleaved rounds with three replicates
per side and Release `-O3 -DNDEBUG`. These are pre/post median CPU-time
ratios. A dash means the comparison was unavailable.

| Lab benchmark | Clang 19 | GCC 14 | Published Mac |
| --- | ---: | ---: | ---: |
| `lab/joint_headon_denied_128x128/64` | 1.40× | — | 1.28× |
| `lab/joint_headon_denied_128x128/256` | 2.45× | — | 2.81× |
| `lab/joint_headon_denied_128x128/512` | 2.46× | — | 4.22× |
| `lab/joint_chain_reset_128x128/128` | 8.64× | — | 14.25× |
| `lab/joint_chain_reset_128x128/512` | 9.48× | — | 15.16× |
| `lab/joint_chain_reset_128x128/1024` | 8.57× | — | 17.27× |
| `lab/joint_scattered_shuffled_1024x1024/4096` | 8.46× | — | — |
| `lab/joint_scattered_shuffled_1024x1024/16384` | 23.72× | — | — |
| `lab/joint_single_file_tail_first_32768x8/4096` | 488.82× | — | — |
| `lab/joint_single_file_tail_first_32768x8/16384` | 2103.76× | — | — |
| `lab/pibt_headon_denied_128x128/64` | 1.31× | 1.12× | — |
| `lab/pibt_headon_denied_128x128/256` | 1.03× | 1.46× | — |
| `lab/pibt_headon_denied_128x128/512` | 1.04× | 1.41× | — |
| `lab/pibt_chain_reset_128x128/128` | 1.29× | 1.06× | — |
| `lab/pibt_chain_reset_128x128/512` | 0.96× | 1.24× | — |
| `lab/pibt_chain_reset_128x128/1024` | 1.20× | 1.44× | — |

Clang's `lab/pibt_chain_reset_128x128/512` was the one slower lab case,
at +3.6% CPU time, even as its instruction count fell from 1.53 million
to 0.98 million per iteration. All six comparable GCC PIBT cases were
faster. The original GCC joint-movement lab runs triggered the mutable
benchmark-barrier miscompile described in the 2026-12-09 GCC barrier
record, so those timings are excluded. The standalone movement counts
agreed across revisions in every cell.

Limits are one device, one session, external power and the stock
unpinned governor. The slowest pre-change line cases used three timed
steps after warm-up. Scattered fixtures use standard-library random
distributions and shuffling, which produced different movement counts
on the two platforms. The scaling fits summarize the measured sizes.
