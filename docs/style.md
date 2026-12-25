# Style

C++ code follows the
[Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html).

## Local Policy

- Format C++ with `clang-format` using the repository `.clang-format`.
- Avoid node allocation and pointer chasing. Use a dense table for compact
  IDs, a sorted `std::vector` for ordered lookups, or an unordered container
  for hash lookups. `std::map`, `std::multimap`, `std::set`, `std::multiset`
  and their `std::pmr` equivalents are banned. A rare exception needs
  review and a reason on the line that names the container. Put it right
  after the angle bracket, where `clang-format` leaves it:

  ```text
  std::map<  // node-container-ok: reference benchmark measures tree insertion
      int, int>
      counts;
  ```

  Explain the include separately. See
  [Git hooks](git-hooks.md#ordered-node-containers).
- Build local test and benchmark targets with project warning flags by default.
- Keep project warnings clean as errors. The `dev-werror`, `dev-asan`,
  `dev-tsan`, `release`, `bench`, `bench-profile`, and `windows-msvc` presets
  enable `TESS_WARNINGS_AS_ERRORS`; CI runs GCC through `dev-werror` too.
- Use `dev-asan` for AddressSanitizer and UndefinedBehaviorSanitizer test
  runs.
- Use `dev-clang-tidy` for opt-in clang-tidy checks when `clang-tidy` is
  installed.
- Use `dev-cppcheck` for opt-in cppcheck analysis when `cppcheck` is
  installed.
- Run clangd with `--clang-tidy --enable-config` so editor diagnostics use the
  project `.clangd` and `.clang-tidy` files.
- Use `.h` for C++ headers.
- Use `.cc` for C++ implementation, test, and benchmark files.
- Keep lines at 80 columns where practical. Exception: never wrap a Mermaid
  `accTitle:` or `accDescr:` line in documentation diagrams — Mermaid treats
  them as single-line directives, and a wrapped continuation makes the whole
  diagram fail to parse and render as raw text.
- Follow the public repository safety rules in the root `AGENTS.md`.

## Exception Specifications

Prefer `noexcept` for public library functions, operators, and hot-loop
accessors unless there is a clear semantic need to propagate exceptions. The
current core shape/key helpers and storage page accessors are intended to be
no-throw.

Compile-time validation failures should use `static_assert` rather than runtime
exceptions. Unchecked hot-loop accessors may remain `noexcept` when their
contract requires valid typed tags, keys, coordinates, or local tile ids.

Tests should make this policy verifiable with `static_assert(noexcept(...))`
coverage for public APIs as they are added.

## Public And Implementation Headers

`cmake/tess-headers.json` defines the stable, optional-stable, experimental,
and implementation-only surfaces. Implementation-only headers are installed
only because public templates include them. Names in `tess::detail`, and direct
inclusion of those implementation headers, carry no source-compatibility
guarantee. Consumer code should include the narrowest compatible header that
owns the API it uses; the
`tess/tess.h` umbrella remains available for convenience but has the highest
compile cost.

## API Documentation

Use Doxygen-style comments for public API contracts. Prioritize ownership and
borrowing, invalidation, allocation behavior, thread safety, checked versus
unchecked entry points, and sparse-residency behavior over restating names or
types. `tools/check_public_docs.py` gates namespace-scope symbols across every
installed header: its list is derived from the header stability manifest, so a
header added to the install set is gated automatically and there is no opt-in
list to edit. Document a new namespace-scope symbol when you add it: the gate requires
every namespace-scope public type and free function in an installed header to
carry a Doxygen comment. It does not validate members, and it accepts an
undocumented declaration when another declaration with the same normalized
signature (including any trailing `requires` clause) in the same namespace is
documented, so it is a floor rather than full API coverage. It rejects inline
namespaces and a header included from more than one namespace as unsupported
constructs rather than guessing their keys.
