---
description: >-
  Spatial span queries in tess: exact box, Euclidean-radius, and
  chunk-local scans emitting allocation-free x-runs.
---

# Span Queries

`include/tess/query/span.h` provides exact, allocation-free spatial span
emitters. A `TileSpan` is one contiguous x-axis run at a single y and z; spans
never cross rows or z slices.

## Public Surface

- `shape_bounds<Shape>()` returns the canonical half-open world box.
- `for_each_box_span<Shape>(box, fn)` clips a half-open box to the shape and
  emits runs in stable z, y, x order.
- `for_each_radius_span<Shape>(center, radius, fn)` emits the exact inclusive
  Euclidean lattice ball, clipped to the shape. Integer square-root correction
  avoids floating-point boundary ambiguity.
- `for_each_chunk_span<Shape>(chunk, local_box, fn)` clips a chunk-local box
  and reports canonical world coordinates. An invalid key asserts when
  assertions are enabled and otherwise returns empty statistics.
- `SpanQueryStats::spans` and `tiles` are 64-bit counters that saturate at
  `UINT64_MAX`.

`TileSpan::x_count` is a 32-bit run length. Wider logical rows split into
adjacent spans without dropping tiles.

Reference tests compare 100,000 seeded box and radius queries across top-down,
vertical, and 3D shapes. The warm emitter path performs no dynamic allocation.
Local five-repetition medians for 512-wide queries measured 678 ns versus
213,076 ns for per-tile rectangular callbacks and 1,789 ns versus 157,203 ns
for radius scanning — roughly 300x and 90x. Both exceed the historical 15%
promotion gate by margins no plausible measurement condition closes, which
is what the promotion decision rested on.

The record for that decision is the 2026-07-22 entry in the [optimization
log archive][span-record]. It states the repetition count and the date and
nothing further: the machine, toolchain, build configuration, and commit
were not recorded. Treat the exact nanosecond figures as screening evidence
from an unreproducible run, not as measurements to compare against.

[span-record]: https://github.com/kindjie/tess/blob/main/docs/planning/optimization-log-archive-2026-07-31.md

Predicate bitsets and chunk summaries are not part of this surface. They need
authoritative predicate identity, mutation-cost evidence, and their separate
4x/2x historical promotion gates before introduction.
