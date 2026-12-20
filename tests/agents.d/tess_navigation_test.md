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
Forward queries allocate nothing after Init. Reverse export allocates two
arrays and may allocate a checked-iterator proxy. Compare default and fitted
Init sizes on a 17-node chain, then verify export storage stays small even
when most nodes in the snapshot are unreachable.
