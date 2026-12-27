## 2026-12-27 - Sliced CRC-32 for world archives

Accepted. A sampling profile of the dense save and load benchmarks put more
than 95% of the time in the bit-at-a-time CRC-32 loop. The replacement folds
eight bytes per step through eight 256-entry tables built at compile time
(8 KiB of constants). Bytes are assembled with shifts, so the result does not
depend on host byte order, and the tail uses the first table.

Counts are per iteration from the process counters, differenced between two
iteration counts to remove startup. All experiments dated 2026-12-27 used
Apple Clang 21 with `-O3 -DNDEBUG` on an Apple M3 Max that was also running
other work.

| Benchmark | Instructions before | After | Cycles before | After |
| --- | ---: | ---: | ---: | ---: |
| `persistence/save_dense_512x512_2_fields` | 43.98 M | 15.26 M | 35.11 M | 3.30 M |
| `persistence/load_dense_512x512_2_fields` | 37.46 M | 9.30 M | 35.56 M | 4.51 M |

The old loop depended on each previous bit, so cycles fell further than
instructions. Hardware CRC instructions were not tried: the x86 one uses a
different polynomial, and a carry-less multiply path would need runtime
dispatch.

A test compares the result with the bitwise definition for every length up
to 41 bytes past the checksum slot and from an odd address. Reading the
wrong table for one byte position fails it and the golden-archive test.
