# 1.x compatibility snapshots

Create an immutable directory named for the complete release version at RC1
and at every stable minor release. Each directory contains:

- `manifest.json`, recording stable and optional-stable headers, direct stable
  aggregate membership, per-header public namespace-scope and `TESS_*` macro
  names, the consumer project and its two executable/test target names, and
  archive fixture metadata;
- a CMake consumer project that uses stable headers only, discovers the
  candidate installation with `find_package(tess CONFIG REQUIRED)`, links
  `tess::tess`, and registers both source and archive consumers as tests; and
- canonical archive fixtures recording their actual wire-format
  version (`world_archive_format_version`), producer version, and fixed-schema
  metadata, plus one `archive_consumer` source that loads every listed fixture
  when passed the snapshot directory.

`tools/check_compatibility_snapshots.py` preserves header classes, direct
aggregate membership, and per-header documented public namespace-scope and
`TESS_*` macro names. It also confines recorded paths to the snapshot, verifies
their portable POSIX-relative spelling, verifies fixture metadata, and
compares released snapshots byte-for-byte with their `v<version>` tags. It
requires the archive consumer's source to name exactly the listed archives as
literal `"/archives/..."` paths. That is a text check: it does not observe a
load, and a path in a comment satisfies it. Running the consumer against the
candidate package is what loads the fixtures.

The checker deliberately does not parse declaration signatures or model C++
semantics; it reuses the documentation gate's namespace-name scanner.
Consumer `CMakeLists.txt` files use one canonical generated form so the checker
can compare them exactly instead of interpreting the CMake language.
Signatures, defaults, aggregate use, fields, overload resolution, macro
configurations, and other language semantics are protected by compiling the
immutable consumer projects against the candidate package, exercising optional
integrations, and reviewing API changes. The name inventory is an inexpensive
tripwire, not a standalone proof of the full support policy.

RC1 and stable `1.x.0` source versions fail the checker until their matching
snapshot exists and exactly matches the current inventories. Pre-1.0
development does not fabricate a future snapshot. The snapshot matching the
version being prepared may precede its tag; every older snapshot must already
have a matching reachable release tag. Snapshot directories are append-only:
never edit a released snapshot to make a compatibility failure disappear.

## Supplementary frozen consumers

Released snapshots cannot gain coverage after their tag, so consumers written
later for an already released version live under `tests/frozen_consumers/`
instead. `tests/frozen_consumers/1.1.0/ecs_sim_consumer.cc` covers the 1.1.0
stable ECS and simulation surface that the 1.1.0 snapshot consumer does not:
`tess/ecs/adapter.h` and `tess/ecs/entity_handle.h`, path agents and their
tick drivers, movement intents and validation, the schedule, delta frames,
event streams, and simulation time. It names every aggregate member, reads
every result and statistics field through structured bindings, switches over
public enums with a `default:` branch, and calls defaulted, positional, and
overloaded signatures, so a source-breaking change there fails to compile.

Its runtime checks assert only documented contracts: the status or
enumerator for a specific input, refusal without mutation, an agent with a
clear route reaching its goal, the occupancy index staying synchronized, the
delta-frame chain and applicability rules, declared defaults, constexpr
arithmetic, and cheap relations that follow from a field's documented
meaning. Incidental values are read but never compared with a constant:
statistics, telemetry and flow-accounting totals, schedule due and run
counts, delta coalescing totals, route lengths, intermediate positions, and
version numbers. A correct later release may change those, and a frozen file
that pinned them would turn an allowed change into a false compatibility
failure.

It was compiled and run against the `v1.1.0` tag before it was frozen. It is
built in the ordinary dev test tree as `tess_frozen_consumer_1_1_0_ecs_sim`,
so every pull request compiles and runs it against the current headers, with
the project's warning flags.

`tests/frozen_consumers/manifest.json` records each file's version, path,
SHA-256, and the tag it was verified against. The snapshot checker rejects a
file whose checksum differs, a file that includes any header not classed
`stable` (experimental, implementation-only, and the optional EnTT and Flecs
adapters included), and a manifest that does not list exactly the files
present. A supplementary consumer is as immutable as a snapshot: never edit
it, or its recorded checksum, to make a compatibility failure disappear. Add a
new file for new coverage instead.

One reason to change a supplement is legitimate: a later 1.x release makes a
deliberate, recorded correction to behaviour that contradicted the documented
contract, under the exceptional-change rule in `docs/support.md`, and the
correction contradicts an assertion in the file. Then:

1. Do not edit the file in place to pass. Replace it with a successor under
   a new name in the same directory, in the same pull request as the
   correction, and point its CMake test at the successor.
2. Change only the contradicted assertion. Demote it to a read, or narrow it
   to what both the old and the corrected behaviour satisfy, so the
   successor still passes against the original tag and its
   `verified_against` stays true. Recheck it against that tag in the same
   pull request. The fix's own regression tests cover the corrected
   behaviour.
3. Remove the old file's manifest entry and add the successor's, with its
   new SHA-256.
4. Add a design-decision fragment that names the assertion, the correction,
   and why the correction is within the support policy.
