- Fixed the Traffic Lab demo reporting ready before it had drawn its first
  frame. A page snapshot taken in that gap carried the ready marker and an
  empty readout, which made the documentation build's browser smoke check
  fail now and then. The first frame now runs before the page reports ready.
