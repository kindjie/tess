- Weighted path searches now use nonzero tie seeds on open unit-cost
  floors and around single blockers. Seeded routes and node counts can
  change. A blocked line can now require full search (about 13× the
  previous instructions on a 256-tile line with one blocker). Zero
  retains the canonical paths and counts.
