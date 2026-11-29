- Fixed several CI gates that could pass without the evidence they report:
  hosted builds and tests now use the runner's cores (at most four), with
  sanitizer tests two at a time and the four slowest TSan cases run
  serially; the weekly property sweep fails unless each property suite has
  a runnable test in its own selection and rejects a zero budget in each;
  the dev job fails when a registered test target contributes no runnable
  CTest test; the Windows allocation-failure step fails if any suite whose
  source gates on injection support selects no test, or a test is skipped;
  long steps outside the required gate time out as failures, and the
  failure reporter no longer drops a run just because a newer one exists;
  release compatibility requires each snapshot's archive consumer source to
  name exactly the archives its manifest lists, a text check that does not
  observe a load; and the portable ZIP test selects the MSVC 14.44 toolset
  and checks for the 19.44 compiler.
