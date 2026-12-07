## 2026-12-06 - Frozen ECS and simulation consumer outside the 1.1.0 snapshot

- The 1.1.0 compatibility snapshot reuses the 1.0.0 consumer, which reaches
  no ECS or simulation header. A supplementary consumer for that surface,
  written against the 1.1.0 stable headers and verified against the
  `v1.1.0` tag, now lives at
  `tests/frozen_consumers/1.1.0/ecs_sim_consumer.cc`.
- It sits outside `compatibility/1.1.0/` because released snapshot
  directories are compared byte-for-byte with their tags. Adding the file
  there would fail that check, and weakening the check would remove the
  guarantee that a snapshot is what was released.
- It is built and run in the ordinary dev test tree rather than in the
  release compatibility job, so every pull request compiles it against the
  current headers with the project's warning flags. A source break in the
  ECS or simulation layer then fails the pull request that causes it, not
  the release run months later.
- A dev-tree test is editable like any other, which a compatibility fixture
  must not be. The manifest's per-file SHA-256, checked by the existing
  snapshot checker on every pull request, makes an edit a visible checker
  failure rather than a quiet fix. The same checker requires stable-only
  includes, so the consumer cannot drift onto surface 1.x does not promise,
  and requires the manifest to list exactly the files present, so an
  unlisted helper cannot escape the checksum. A tag comparison was not used
  because the consumer was written after its tag.
- Its runtime checks assert only documented contracts: statuses and
  enumerators for specific inputs, refusal without mutation, arrival on a
  clear route, index synchronization, delta-frame chain and applicability
  rules, declared defaults, constexpr arithmetic, and cheap relations that
  follow from documented field meanings. Statistics, accounting totals,
  schedule counts, coalescing totals, route lengths, intermediate positions,
  and version numbers are read through structured bindings but never
  compared with a constant. An early draft pinned several such values from
  observed output; a frozen file that pins incidental values would turn an
  allowed change into a false compatibility failure, so they were removed
  before the file was frozen.
- The one legitimate change is a deliberate, recorded 1.x behaviour
  correction that contradicts an assertion. The file is not edited in place
  to pass: a successor replaces it in the same pull request as the
  correction, changing only that assertion so the successor still passes
  against the original tag, and the manifest checksum is updated. A
  design-decision fragment names the assertion, the correction, and why the
  correction is within the support policy.
- The next minor snapshot's consumer should absorb this coverage, so the
  supplement does not become a permanent second mechanism.
