---
title: Install the tess Header-Only C++20 Library
description: >-
  Install tess with portable headers, CMake FetchContent, add_subdirectory,
  or an installed package, with no required runtime dependencies.
---

# Installation

The library is header-only. Every consumer needs a C++20 compiler; CMake 3.25
or newer is required only for the CMake integration paths. tess itself adds no
runtime or link dependency. GoogleTest and Google Benchmark are development
dependencies. EnTT, Flecs, Dear ImGui, and WebGPU are optional integration
dependencies supplied by consumers that enable those headers.

Tests use GoogleTest and benchmarks use Google Benchmark. CMake fetches
pinned versions unless you select compatible system packages with
`TESS_USE_SYSTEM_DEPENDENCIES`. EnTT and Flecs examples have separate
options. The browser diagnostics build fetches its own pinned Dear ImGui
source.

`TESS_BUILD_TESTING` defaults to on for a top-level build, so a bare
`cmake -B build` normally fetches GoogleTest. For an offline checkout,
use the `examples` preset or configure with `-DTESS_BUILD_TESTING=OFF`.
Tests default to off when tess is a subproject.

What tess guarantees once integrated — exceptions, RTTI, determinism
across thread counts, thread ownership, and steady-state allocations —
is in the [integration policy](integration-policy.md).

## Portable headers archive

Each release since `v0.13.0` provides three assets, produced and tested
together by the exact-commit release workflow:

- `tess-<version>-headers.tar.gz`
- `tess-<version>-headers.zip`
- `SHA256SUMS`

Download all three from the release, verify the archive before extracting it,
and place the versioned root under the application's vendor directory:

```sh
version=RELEASE_VERSION
sha256sum --check SHA256SUMS
tar -xzf "tess-$version-headers.tar.gz"
mkdir -p vendor
mv "tess-$version" vendor/tess
c++ -std=c++20 -Ivendor/tess/include main.cc -o app
```

On macOS, `shasum -a 256` can verify each digest from `SHA256SUMS`. PowerShell
consumers can use `Get-FileHash -Algorithm SHA256`. The zip and tar archives
extract to byte-identical trees containing the complete installed header
surface, `LICENSE`, `VERSION`, and `SOURCE_COMMIT`.

This is the supported no-CMake distribution boundary. GitHub's automatic
source archives and arbitrary source checkouts contain `version.h.in`, while
the tested portable asset contains the concrete `tess/version.h`. Do not copy
the repository's raw `include/` tree as a substitute.

Build-wide options remain the consumer's responsibility when invoking a
compiler directly. In particular, use one exception mode and one value for
`TESS_ENABLE_ASSERTS` and `TESS_ENABLE_DIAGNOSTICS` across every translation
unit; see the [integration policy](integration-policy.md).

## FetchContent

Pin a release tag or immutable commit rather than a moving branch. The
recipe below pins the release tag:

```cmake
include(FetchContent)
FetchContent_Declare(
  tess
  GIT_REPOSITORY https://github.com/kindjie/tess.git
  GIT_TAG v1.2.0
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(tess)
target_link_libraries(my_target PRIVATE tess::tess)
```

To pin a commit instead, replace the tag with the full commit hash and delete
the `GIT_SHALLOW TRUE` line: CMake supports shallow clones only for branch and
tag names, not for a commit hash.

Because tess sees itself as a subproject, its tests and examples default off
and no development dependency is downloaded. The same defaults apply when
vendoring the source with `add_subdirectory`.

tess still adds its install rules and `tess-targets` export when embedded. Set
`TESS_INSTALL=OFF` before adding it to leave them out. Keep the default if your
project installs an export of a static library that links `tess::tess`, even
privately: CMake then requires tess to be in an export set, and configuring
fails with "requires target "tess" that is not in any export set" otherwise.

## Installed CMake package

The `consumer` preset configures a headers-only install: no tests, examples,
benchmarks, warnings-as-errors, or network fetches.

```sh
cmake --preset consumer
cmake --install build/consumer --prefix "$HOME/.local"
```

Equivalently, without presets:
`cmake -B build -DTESS_BUILD_TESTING=OFF -DTESS_BUILD_EXAMPLES=OFF` followed
by `cmake --install build --prefix ...`.

Point an application at a non-system prefix during its configure step:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"
```

Then consume the exported target:

```cmake
find_package(tess CONFIG REQUIRED)
target_link_libraries(my_target PRIVATE tess::tess)
```

This development checkout identifies itself as `1.3.0-dev`. Prerelease
packages deliberately reject versioned requests, so an install of this
checkout is discovered unversioned, as above. Versioned discovery accepts
compatible 1.x releases at or above the requested version. Once `v1.3.0` is
released, request its minor line with
`find_package(tess 1.3 CONFIG REQUIRED)`. The packaging guide for the latest
release, reachable through the version selector, shows its versioned request.

## Choose an include surface

The public CMake target is `tess::tess`. For a focused include surface, use
`<tess/pathfinding.h>` for worlds and routing, `<tess/simulation.h>` for that
plus queued operations, the schedule and phase executor, agents, movement,
the custom-ECS interface, and `DeltaFrame`, or
`<tess/tess.h>` for the broad compatibility umbrella, which adds event
streams, async work, spatial coordination, persistence, block pipelines,
span queries, diagnostics and GPU descriptors. All three are dependency-free.
Include `<tess/io.h>` and `<tess/maintenance.h>` separately when needed.
Experimental navigation, experimental helpers and optional integrations
also have their own headers.
The independently gated EnTT and Flecs adapters and the Dear ImGui panels
are opt-in headers that consumers include after their corresponding
third-party header; see
[ECS integration](architecture/ecs.md) and
[Diagnostics](architecture/diagnostics.md). Header support is defined by
`cmake/tess-headers.json`: stable and optional-stable headers carry the 1.x
source contract, experimental headers do not, and implementation-only headers
must not be included directly. Prefer the narrowest stable header in
compile-sensitive code.

## Package-manager status

No tess recipe has been accepted into vcpkg or Conan Center yet, so the
installed-package and `FetchContent` paths above remain the supported ones.

The repository does carry both recipes, so the packaging shape can be proven
before anything is proposed to a central registry:

- `conanfile.py` — a Conan 2 recipe. tess is declared a `header-library`
  whose package id clears settings, so one package serves every compiler and
  build type.
  CMake consumers load the package's own installed `tess-config.cmake`, not
  one generated by `CMakeDeps`: the recipe disables `CMakeDeps` generation
  for tess and lists the config directory as a build directory, which the
  `CMakeToolchain` generator adds to `CMAKE_PREFIX_PATH`. A consumer that used
  `CMakeDeps` without `CMakeToolchain` must now use the toolchain, or point
  `tess_DIR` at the package's `lib/cmake/tess`. The test package checks
  `TESS_EXPECTED_VERSION`. With an existing Conan 2 compiler profile, run

  ```sh
  TESS_EXPECTED_VERSION=1.3.0-dev conan create . \
    --build=missing -s compiler.cppstd=20
  ```
- `ports/tess/` — a checkout-based vcpkg overlay port. Use it with
  this command from the repository root:

  ```console
  vcpkg install tess --overlay-ports=ports --binarysource=clear
  ```

  It packages that checkout directly, including local commits, without
  downloading a release archive. Keep `--binarysource=clear`: vcpkg's ABI hash
  covers the port directory but not the checkout files referenced from outside
  it. The default binary cache could otherwise restore stale headers after a
  local source change.

Both recipes use the `consumer` preset's option set and the project's
installation rules. They expose the same headers that
`find_package(tess CONFIG REQUIRED)` discovers.
`tests/test_packaging_recipes.py` checks the options and the version
declared in `cmake/tess-version.cmake`.

Ordinary change CI checks the recipes' contents and correspondence without
installing either package manager. Exact-SHA release CI additionally installs
the checkout overlay with pinned vcpkg and runs an installed-package consumer,
then installs the hashed Conan 2.31.1 wheel, creates the package, and runs its
test package. A future central-registry vcpkg recipe should fetch and hash this
public stable release instead of using the checkout overlay's local source
path.
