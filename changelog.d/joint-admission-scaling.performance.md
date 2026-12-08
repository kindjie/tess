- Joint movement admission scales better when agents arrive in spawn order
  or form long moving or blocked queues. In a local one-step benchmark,
  65,536 shuffled agents went from 819 ms to 5.94 ms. At 32,768 agents a
  tail-first convoy went from 13.9 s to 1.44 ms, and a head-first blocked
  queue went from 11.5 s to 1.04 ms. Admission results, span-order
  tie-breaks, and observer order are unchanged.
