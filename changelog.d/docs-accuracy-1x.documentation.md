- The residency guide and the guide's decision chart now list the subsystems
  that compile only against `AlwaysResidentWorld`: queued operations and
  `AutoExecTask`, PIBT movement, distance-field products and
  `nearest_target`, and weighted and portal route products. Raw distance
  fields still support sparse worlds.
- `DeltaFrame` documentation now states that the record accessors, including
  `overlay_nodes()`, and `empty()` fail fast in every build once the
  collector's next `publish()`, a `reserve()`, a move, or its destruction has
  invalidated the frame; that `header` stays readable while the frame object
  lives; and that Tess performs no generation check on a span already
  extracted from a frame.
- The integration policy now names every experimental header, states that
  the stable `tess::maintenance` aliases cover the members and semantics of
  the types they name, and lists the dense-only subsystems.
- The support policy now states the deprecation and exceptional-correction
  rules for the 1.x line, and the security policy names the 1.x line.
- Determinism claims on the README, home page, and use-case page are scoped
  to one toolchain and build configuration with deterministic kernels.
- The compatibility evidence page now says what the frozen consumers
  exercise and what they do not.
- The README and home page quickstart is now the complete
  `examples/quickstart.cc` program with commands to build it from the release
  archive or a clone. Both pages gained a "when to use tess, and when not"
  section.
- The FetchContent recipe now explains that pinning a commit hash requires
  removing `GIT_SHALLOW TRUE`.
- The performance page now says which CI timing checks gate merges (none),
  which gate scheduled runs, and which ceilings are still bootstrap values;
  labels the 100-agent tick figures as warm ticks that include an agent
  reset; and describes the bare-metal campaign's process-wide CPU mask.
- `World::meta()` now documents that `content_version` and
  `topology_version` are library-owned and must never be assigned, including
  by restoring a saved `ChunkMeta`.
- The roadmap now lists what is open after 1.0, with the record that owns
  each item.
