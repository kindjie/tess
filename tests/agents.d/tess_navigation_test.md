# tess_navigation_test

Exact composition and resumable route/guidance contracts. Tiny work allowances
must cover initialization, edge enumeration and reconstruction, not just node
expansion. Independent weighted oracle tests belong beside these examples.
Zero-cost cycles deliberately defeat strict distance-descent extraction.

Direct graph lookup covers invalid graphs, missing nodes and cursors; the first
assertion rejects a still-indexed edge deterministically before absent storage.

The directed chain has no stale pops. Its item equation isolates settlements
from edge, export and reconstruction work. Count allocations after Init,
including publication, with all assertions outside the measured scope.
Allow at most one allocating item per doubling from 32 labels and one
more for reverse export. Each can allocate the value and index arrays
and, with checked iterators, a proxy. Exercise both sides of growth
boundaries. Compare default and fitted Init sizes on 17-node and 65,536-node
graphs and check that exporting 17 reached labels stays small on both.
