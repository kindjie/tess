## 2026-11-29 - Block iteration checks sparse residency per chunk

- The block layer keeps compiling against sparse worlds; restricting it to
  always-resident worlds at compile time would break code that builds
  today. Each `ChunkView` instead resolves a sparse key once with the
  world's checked lookup and fails fast with a diagnostic, in every build,
  on a key that is not resident. That is one compare per chunk and nothing
  per tile; an always-resident world binds with the unchecked lookup.
- A chunk domain is a snapshot of keys. Evicting a chunk it names expires
  it, and iterating it afterwards stops the process rather than loading or
  skipping the chunk, so a stale domain cannot silently change a kernel's
  result.
