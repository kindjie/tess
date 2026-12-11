- Marking a chunk dirty on an always-resident world is now forced inline.
  Clang 19 on x86-64 had left the helper behind `World::mark_dirty` out of
  line, so the dirty marks an `AutoExecTask` merges after a run each paid
  a function call and a 48-byte copy. On a Zen 2 Linux handheld a
  scheduler tick that merges 64 dirty chunks went from 2,388 ns to
  1,856 ns under Clang 19 (6.2% fewer instructions), and used 1.3% fewer
  instructions under GCC 14. Behaviour and every precondition check are
  unchanged.
