# tess_frozen_consumer_1_1_0_ecs_sim

- `tess_frozen_consumer_1_1_0_ecs_sim`: builds and runs
  `tests/frozen_consumers/1.1.0/ecs_sim_consumer.cc`, a self-checking
  program written against the 1.1.0 stable ECS and simulation headers and
  verified against the `v1.1.0` tag. It spells aggregates with every member
  named, reads every result and statistics field through structured
  bindings, switches over public enums with a `default:` branch, and calls
  defaulted, positional, and overloaded signatures, so a source-breaking
  change to that surface fails this build. Its runtime checks assert only
  documented contracts; statistics, totals, counts, route lengths, and
  versions are read but not compared. The file is frozen:
  `tests/frozen_consumers/manifest.json` pins its SHA-256 and
  `tools/check_compatibility_snapshots.py` rejects any edit. A failure is a
  compatibility regression in the library, never a reason to edit the
  consumer. The only exception is a recorded 1.x behaviour correction,
  handled by the successor procedure in `compatibility/README.md`.
