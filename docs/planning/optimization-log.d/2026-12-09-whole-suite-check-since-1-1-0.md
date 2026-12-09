## 2026-12-09 - Whole-suite check of the library changes since 1.1.0

**Decision:** no change merged since 1.1.0 raises instructions per
iteration by more than 1% on any shared benchmark. One lab case is about
4% slower in CPU time with fewer instructions; it is recorded here and
left as is.

The check compared unmodified trees at the `v1.1.0` tag (`b3e62779`) and
at `47b7b398`, built with Clang 19.1.7 in Release on a Zen 2 SteamOS
handheld. It covered both benchmark binaries, normal and diagnostics.
User-mode instructions and branches per iteration used the fixed-N total
minus the one-iteration total, divided by N minus one, with the same N
on both sides.

Of 536 shared binary and registration pairs, 532 gave an estimate. The
four others are two manual-time registrations per binary that fix their
own iteration counts; their equal-iteration process totals differ by
less than 0.04%.

| Instructions per iteration | Pairs |
| --- | ---: |
| Within ±1% | 508 |
| Lower by more than 1% | 24 |
| Higher by more than 1% | 0 |

The 24 lower pairs are the joint and PIBT movement lab cases in both
binaries, from -92.6% (`lab/joint_chain_reset_128x128/1024`) to -10.9%
(`lab/pibt_chain_reset_128x128/128`). Four joint scaling registrations
exist only at the head and have no comparison.

CPU timing ran eight interleaved rounds over those 24 pairs and four
unchanged controls; round one was discarded because the governor could
not be pinned. Twenty pairs were faster by more than 3% in every
retained round. `lab/pibt_headon_denied_128x128/256` (normal, -2.56%)
and `/512` (diagnostics, -3.11%) fell short of that criterion.
`lab/pibt_chain_reset_128x128/512` was slower in both binaries, +3.93%
and +4.27%, while its instructions fell 35.7%. Three controls stayed
within ±0.1% by median; one diagnostics control ranged from -10.1% to
+9.4% across rounds, so timing differences in that binary below about
10% rest on the instruction counts, not the clock.

Limits are one device, one session, one compiler and the stock unpinned
governor. The comparison is between full builds, so it combines library,
benchmark-source and layout effects. GCC was not scanned.
