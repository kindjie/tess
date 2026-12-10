---
description: >-
  The tess stability policy: the 1.x source-compatibility promise,
  archive format support, and the exclusions that bound both.
---

# Support and compatibility

Use [GitHub Discussions](https://github.com/kindjie/tess/discussions) for
adoption questions and design conversations. Use
[GitHub Issues](https://github.com/kindjie/tess/issues) for reproducible bugs
and focused feature requests. Security reports should follow the repository's
[security policy](https://github.com/kindjie/tess/security/policy) rather than
being filed publicly.

The `0.x` releases were pre-stable: their public APIs and data layouts
changed between minor versions, and the [1.0 upgrade guide](upgrade-1.0.md)
lists the changes from the last of them. From 1.0.0 on, the contract below
applies. See the [1.2 upgrade guide](upgrade-1.2.md) for changes from 1.1.0
and the [1.1 upgrade guide](upgrade-1.1.md) for changes from 1.0.0.
Release tags are the supported consumption points;
pin a tag or commit rather than a branch. The [roadmap](roadmap.md) records
what is shipped, deferred, and out of scope.

## The 1.x compatibility contract

Within the 1.x release line, tess preserves source compatibility for:

- documented APIs declared by `stable` and `optional-stable` headers;
- documented configuration macros;
- the `tess::tess` CMake target and installed-package entry points;
- portable release assets named `tess-<version>-headers.tar.gz` and `.zip`,
  each rooted at `tess-<version>/` with the complete installed `include/tess/`
  tree;
- direct membership of the stable aggregate headers; and
- archive format v2, including loading fixtures produced by earlier 1.x
  releases.

The stable maintenance contract covers documented names and semantics in
`tess/maintenance.h` and `tess/maintenance/`, including the immediate backend,
registered handles and results, the structural backend boundary, and the
external chunk adapter. It does not cover the experimental FIFO,
queued-coalescing, dirty-bit, or virtual scheduler spellings, even when an
application explicitly supplies one of those backend types to the stable
facade. The stable maintenance names are aliases of types defined in
experimental headers; the documented members and semantics of each aliased
type are covered through its stable alias.

Direct aggregate membership remains unconditional. Existing aggregate types
remain aggregates, and public data-member sets on existing stable types remain
fixed, so constructors, hidden state, or fields cannot break aggregate or
structured-binding users. Enumerator order is append-only. New overloads of an
existing callable are excluded because they can make existing calls and
address-taking ambiguous; additive behavior uses a distinctly named method,
type, or entry point.

`cmake/tess-headers.json` is the machine-readable source of truth for header
stability. Every installed header has exactly one classification:

- `stable` headers form the dependency-free supported surface;
- `optional-stable` headers are supported when the named third-party
  integration is enabled;
- `experimental` headers are installed for evaluation but may change or be
  removed in any release; and
- `implementation-only` headers are installed only because public templates
  depend on them and must not be included directly.

The contract does not cover ABI or object layout, binary compatibility,
mixing tess versions or build-wide configurations across translation units,
implementation names, or identity-token comparisons across dynamic-library
boundaries. Rebuild all consuming translation units together with one tess
version and one macro configuration.

The current dense signatures for queued operations, field products, and PIBT
are part of the stable source contract. Sparse support must arrive through new
entry points rather than changing those signatures or adding ambiguous
overloads.

Compatibility is enforced in layers. Snapshots protect header classes, direct
aggregate membership, and per-header documented public namespace-scope and
`TESS_*` macro names. Installed and optional-integration builds, immutable
source-consumer fixtures (for the slice the
[compatibility evidence](architecture/compatibility.md) page lists), archive
fixtures, and release review cover C++ semantics. The snapshot checker
deliberately does not parse declaration signatures or model C++ semantics and
is not represented as a complete proof of this policy.

## Deprecation and exceptional corrections

A stable API may be deprecated in a 1.x minor release. Removal waits for the
next major version unless the exceptional correction process applies.
Deprecation notes must name the replacement and the earliest permitted major
release for removal.

Security fixes, removal of undefined behavior, and corrections to behavior
that contradicts the documented contract may require an exceptional change.
Such a change needs a decision-log entry, migration guidance, and the smallest
practical compatibility break. SemVer must not be used to preserve a known
memory-safety defect.

## Toolchain floors

The required language baseline is C++20. Release evidence continuously builds
and runs the stable surface with:

- GCC 12 and Clang 16 on Ubuntu 24.04;
- AppleClang from Xcode 16.0 on macOS 15;
- MSVC 19.44 from Visual Studio 2022 17.14; and
- CMake 3.25.3 through configure, install, package discovery, consumer build,
  and execution.

Current compiler and CMake versions are tested separately. Stable surfaces are
also compiled and run without RTTI on every compiler family, using `-fno-rtti`
or `/GR-`. Exact release cells and their results are recorded in the release
evidence artifact, which bundles checksummed job logs recording the actual tool
versions for each platform cell and retains the workflow-run URL as provenance.
