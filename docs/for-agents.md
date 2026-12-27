---
description: >-
  How coding agents should consume the tess C++20 library: entry points,
  conventions, and the documentation map.
---

# Adopting tess programmatically

Start with the quickstart and compare its output with the text below.
Then choose the examples that exercise the APIs you plan to use.

## Install and verify

Consume the library per the [installation guide](packaging.md).
`FetchContent` pinned to the release tag is the one-block CMake path. For a
compiler-only environment, download the release's portable headers archive and
`SHA256SUMS`, verify it, extract it, and add `<root>/include` to the compiler
search path. That asset contains the same installed headers tested by the CMake
package, including its concrete `tess/version.h`; a raw source archive does
not. To check the toolchain from a source checkout, run the quickstart
with the dependency-free native examples preset.

```sh
cmake --preset examples
cmake --build --preset examples
./build/examples/examples/tess_quickstart
```

Expected stdout, byte-exact (CI enforces this against
`examples/quickstart.cc`):

<!-- tess-output: quickstart source=examples/quickstart.cc -->
```text
path: [Coord3{0, 0, 0}, Coord3{1, 0, 0}, Coord3{2, 0, 0}, Coord3{2, 1, 0}]
cost: 3
```
<!-- /tess-output -->

Check each executable's exit status. Some failures produce no diagnostic.
For both Traffic Lab model binaries, pass `--self-check-smoke` during a
sweep. Reserve the exhaustive run for acceptance testing. The congestion
runner reports wall admission through its exit status. Inspect its output
separately for simulation outcomes.

The preset includes native checks for shared browser models. Build browser
artifacts separately with `tools/build_web_demo.sh`. EnTT and Flecs examples
require their integration options. Check installed-package consumption
separately as described in [installation](packaging.md).

## Trust model for generated code

- **Snippet checks.** `tools/check_doc_snippets.py` compares annotated
  C++ fences with named source regions after normalizing indentation and
  boundary newlines. It checks CMake source registration. Compilation and
  execution happen separately.
- **Header support follows the stability manifest.** Include the
  `<tess/tess.h>` umbrella, one of the aggregates such as
  `<tess/pathfinding.h>` or `<tess/simulation.h>`, or the narrowest header
  that owns the API -- the last is preferable in compile-sensitive code.
  The quickstart uses the `<tess/io.h>` and `<tess/pathfinding.h>`
  aggregates. Stable and optional-stable headers are the
  supported 1.x source surface; experimental and implementation-only headers
  are not. See [installation](packaging.md).
  `tools/check_public_surface.py` checks detected namespace-scope public
  names, including experimental ones, against
  `docs/architecture/surface.json` and the mapped pages. Review member
  coverage and the accuracy of the text separately.
- **Determinism enables self-checks.** Queued operations with identical
  inputs and deterministic, operation-local kernels reproduce identical
  results at any worker count (see the
  [determinism policy](integration-policy.md#determinism-across-thread-counts)),
  so generated integration tests can assert exact costs, orders, and
  versions rather than tolerances, provided the test's own code is
  reproducible.
- **Unshipped features are labeled.** The [roadmap](roadmap.md) lists
  designed-but-deferred APIs; do not generate code against them.

## Route by task

- Choosing APIs for a workload: [getting-started](getting-started.md),
  then the [pathfinding note](architecture/path.md).
- Semantics and contracts: the [Concepts pages](architecture/README.md)
  are normative.
- Failure triage: check the exit status and any diagnostics. Compile-time
  schema and concept errors name the violated requirement.
