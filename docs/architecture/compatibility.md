---
description: >-
  Evidence layers behind the tess 1.x source-compatibility contract:
  snapshots, frozen consumers, and archive format v2 fixtures.
---

# Compatibility evidence

Tess uses several independent evidence layers for the 1.x source-compatibility
contract. No repository-maintained parser attempts to model C++ declarations,
lookup, overload resolution, aggregate rules, or preprocessing semantics.

Compatibility snapshots provide mechanical, append-only evidence at RC1 and
each stable minor release. They record:

- stable and optional-stable header membership;
- direct stable-aggregate includes;
- documented public namespace-scope and `TESS_*` macro names per header;
- one canonical installed-package consumer project with distinct source and
  archive-loader executables; and
- archive format v2 fixtures with strict producer and schema metadata.

The snapshot checker confines portable POSIX-relative paths to their snapshot,
requires the canonical CMake project byte-for-byte, and compares released
snapshots with their release tags. Per-header name inventories are inexpensive
removal tripwires; they are not a semantic representation of the C++ API.

The compiled immutable consumers are frozen source-level evidence for a narrow
slice of the surface. The 1.0.0 source consumer includes `<tess/tess.h>` and
exercises dense `AlwaysResidentWorld` storage, movement classes including
`OverlayCost`, `astar_path`, `weighted_astar_path`,
`build_distance_field_product`, `UnitRouteCache` with `cached_astar_path`, and
archive save and load. Its archive consumer loads dense and sparse archive
fixtures. Both are built in one default configuration against the installed
package by the release compatibility job of release-mode CI; ordinary CI runs
the snapshot checker. The 1.1.0 snapshot reuses the 1.0.0 consumer sources
unchanged, because 1.1.0 added no stable header or documented public name;
its archive fixtures were produced by 1.1.0.

No frozen consumer exercises queued operations or executors, simulation,
maintenance, block kernels, spatial queries, ECS, GPU, diagnostics, the path
runtime, sparse-world path queries, or optional integrations, and none is built
exception-free or with diagnostics enabled. For those parts, and for
signatures, defaults, fields, overload resolution, aggregate initialization,
and macro configurations outside the consumers' reach, the evidence is the
repository's own tests, examples, and installed-package and
optional-integration builds across the supported toolchain matrix, which show
that the current headers compile and behave as documented but not that they
still accept code written against an earlier release; archive fixture loads;
and review of API changes against the support policy. The current
compatibility promises and exclusions are in
[the support policy](../support.md).
