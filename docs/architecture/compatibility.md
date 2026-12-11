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

The 1.2.0 snapshot carries forward the 1.1.0 source consumer and the
supplementary ECS and simulation coverage below. It also checks
`UnitRouteStaleness::WholeWorldExactKeyOnly` and
`restore_occupancy_from_index`. The header classes and direct aggregate
membership match 1.1.0. The public-name inventory adds only
`restore_occupancy_from_index` in `tess/ecs/adapter.h`. The new enumerator
is covered by the compiled consumer because the scanner records the enum
type and does not enumerate its members. Both archive fixtures were
produced by 1.2.0.

A supplementary frozen consumer,
`tests/frozen_consumers/1.1.0/ecs_sim_consumer.cc`, covers the stable ECS and
simulation surface of 1.1.0: the ECS adapter concepts, shared components,
`PathAgentBatch`, `TileOccupancyIndex`, and the indexed and ECS tick drivers;
path agents and their tick drivers; movement intents and validation; the
schedule; delta frames; event streams; and simulation time. It spells aggregates
with every member named, reads every result and statistics field, switches over
public enums with a `default:` branch, and calls defaulted, positional, and
overloaded signatures. Its runtime checks assert only documented contracts and
cheap relations that follow from documented field meanings; statistics,
accounting totals, counts, route lengths, intermediate positions, and version
numbers are read but never compared with a constant, because a correct later
release may change them. It was compiled and run against the `v1.1.0` tag before
it was frozen. It lives outside `compatibility/1.1.0/` because released
snapshots are compared byte-for-byte with their tags. It is built and run in the
ordinary dev test tree, so every pull request checks it against the current
headers rather than only release-mode CI against the installed package. Its
manifest pins a SHA-256 per file, and the snapshot checker rejects an edited
file, an include of any header not classed `stable`, and an unlisted file. It
must never be edited to make a compatibility failure disappear. The one
legitimate change is a deliberate, recorded 1.x behaviour correction that
contradicts one of its assertions: the file is then replaced by a successor in
the same pull request as the correction, the manifest checksum is updated, and
a design-decision fragment names the assertion, the correction, and why the
correction is within the support policy. `compatibility/README.md` gives the
procedure.

No frozen consumer exercises queued operations or executors, maintenance,
block kernels, spatial queries, GPU, diagnostics beyond flow accounting, the
path runtime beyond what path agents drive, sparse-world path queries, the
auto-execution, joint-movement, PIBT, scheduler, render-delta, and
asynchronous-work simulation headers, or optional integrations, and none is
built exception-free or with diagnostics enabled. For those parts, and for
signatures, defaults, fields, overload resolution, aggregate initialization,
and macro configurations outside the consumers' reach, the evidence is the
repository's own tests, examples, and installed-package and
optional-integration builds across the supported toolchain matrix, which show
that the current headers compile and behave as documented but not that they
still accept code written against an earlier release; archive fixture loads;
and review of API changes against the support policy. The current
compatibility promises and exclusions are in
[the support policy](../support.md).
