# tess_path_movement_class_test

- `tess_path_movement_class_test`: pins movement-class parity with raw tags
  across unit, weighted, field, cache, runtime, agent, and provider-aware paths.
  The central contract is plan equals commit: every accepted step validates as
  `Moved` under the same class, while endpoint failures remain class-specific.
  Missing provider topology reports `StaleTopology` and outranks a blocked
  regular edge; an unavailable transition between passable endpoints reports
  `Blocked`, while a valid regular edge bypasses provider enumeration. Sparse
  uncertainty remains `Indeterminate`.
  Runtime and direct route caches bind provider type, live instance, revision,
  scale, and movement class so alternating callers cannot receive one another's
  routes. Exact unrepresentable costs report `CostOverflow`; a provider
  exception cannot turn a partially built distance field into `NoPath`.
  Unit and weighted field readers report `NotComputed` when changed world data
  leaves no valid descent through an otherwise finite field gradient.
  Provider-aware weighted search retains its five-argument function type while
  exposing seeded ties as a separate overload.
- The cross-shape and sparse-to-dense field cases read a start inside the
  built arrays first (see their comments), so a missing check fails an
  assertion instead of reading past the arrays. The residency-layout case
  loads its two chunks in reverse key order so that slot order and key order
  disagree; with the natural order a dense read of the sparse field would
  happen to see the right labels. None of these cases claims that another
  world of the same shape, residency policy and capacity is rejected: scratch
  fields are not bound to a world object or its content.
- `InterruptingShortcutProvider` gives the start a finite tentative label
  before it throws; the older throwing-provider fixture leaves the start
  unreached and therefore cannot show a tentative route being served.
- The `FaceProbes` cases compare each regular probe with a direct reading of
  the world. Same-chunk steps take a shortcut that boundary steps do not, so
  the shapes include one-tile chunk axes, a vertical slice and a partly
  resident sparse world.
