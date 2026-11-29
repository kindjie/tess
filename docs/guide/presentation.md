---
description: >-
  Presenting tess worlds: DeltaFrame render bridging, versioned change
  sets, and keeping the renderer outside the simulation.
---

# Presentation

**The decision:** does anything observe the world on a different cadence,
thread, or process than the simulation tick? If yes, publish versioned
`DeltaFrame`s; if no, omit the render bridge — it is optional, and
nothing else depends on it.

## Branches

| Branch | Pick when |
| --- | --- |
| Headless | servers, batch experiments, tests: no observer exists, so skip `DeltaCollector` entirely |
| DeltaFrame consumer | any renderer, UI, or network mirror: the consumer owns shadow state, applies immutable versioned frames, and resynchronizes on gaps |

Consumers never rescan the world: frame records carry either individual
changed tiles or box-granular dirty bounds, and the consumer re-reads
the named tiles — or repaints the recorded box — from the authoritative
world (or receives values over its own channel). Frame versions make
missed frames detectable and recovery explicit rather than silent.

## What it looks like

<!-- tess-snippet: getting-render-deltas source=examples/documentation.cc -->
```cpp
tess::collect_tile_deltas(deltas, world, kTerrainDirty);
const auto frame = deltas.publish();
```
<!-- /tess-snippet -->

The frame **borrows** the collector's storage; it does not own it. Its
spans stay valid until the next `publish()` or `reserve()` on that
collector, or until the collector is moved or destroyed — apply the
frame, or copy what you need out of it, before publishing again. Its
`header` is a value and outlives all of that, which is why version and
gap checks are safe to keep.

A `DeltaCollector` is also not copyable, and a moved-from one behaves as
if cleared: its next frame is truncated so your consumer resyncs rather
than silently accepting an empty one. Reuse it by assigning a fresh
collector, or by `clear()` and a baseline.

When a baseline supersedes pending tile deltas, each baseline chunk record
carries the combined mask of the baseline and the pending collections.

That matters most for the branch this page recommends. "Different
cadence, thread, or process" describes the *consumer*, not the frame: a
`DeltaCollector` is externally synchronized like every other tess
scratch, so what crosses a thread or socket is applied shadow state or a
copy of the records — never the `DeltaFrame` itself, whose spans point
into memory the simulation thread is about to refill. The frame itself
checks for this: after a publish, reserve, move, or destruction of its
collector, the record accessors (`chunks()`, `tiles()`, `entities()`,
`overlays()`, `overlay_nodes()`) and `empty()` print a message and abort
the process, in every build; `header` stays readable while the frame object
lives. Tess performs no generation check on a span you already extracted
(`frame.tiles()` and the like) and kept past the next publish: it reads
records that are being cleared and refilled.

## Learn and specify

- Teach: [getting-started §8](../getting-started.md), rung 8;
  `examples/render_delta_consumer.cc` rebuilds a shadow grid from frames
  alone, and `examples/colony_2d.cc` shows the bridge inside a full
  schedule loop.
- Specify: [simulation note](../architecture/simulation.md) — collection,
  publication, versioning, resync.
