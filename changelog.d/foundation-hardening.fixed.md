- Region graphs discard provider landings outside the source chunk and its
  regular-step neighbors, including when tracking missing sparse topology.
- The stable maintenance header compiles on 32-bit targets. FIFO, queued
  coalescing, and dirty-bit schedulers report pending work while a drain
  holds claimed tasks.
- Invalid occupancy move sources and runtime block write policies fail
  fast with a diagnostic in every build.
- Sparse worlds cap the resident slot pool at the world's chunk count,
  even when supplied with a budget large enough for more pages.
- Runtime type identities remain distinct when the linker folds identical
  read-only data.
