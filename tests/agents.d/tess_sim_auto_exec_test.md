# tess_sim_auto_exec_test

- `tess_sim_auto_exec_test`: pins the scheduled auto-exec pipeline against its
  manual equivalent and across serial and pooled execution. Dirty metadata is
  merged per phase: merging only the last phase would lose earlier writes in a
  write-then-read split. On a throwing kernel, started work remains
  conservatively dirty, completions clear, queued operations remain recoverable,
  and the next run cannot drain ghost results. The next completed run also
  returns the dirty bits of the phases that had started; the comment on
  `enqueue_three_phase_frame` says why its same-chunk writes name different
  fields. This also runs under TSan.
