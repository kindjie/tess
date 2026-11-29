## 2026-11-29 - CI gates prove the evidence they report

- Hosted jobs build and test at the runner's logical core count, capped at
  four and read on the runner, because private-repository runners have two.
  Sanitizer test steps run two tests at a time until a hosted run has
  measured their memory and timing in parallel. The four cases that used 60
  per cent or more of their timeout when run alone under TSan are marked
  `RUN_SERIAL` rather than given longer timeouts. This keeps parallel load
  off the slowest cases; it does not rule out timing flakes elsewhere.
- An optimized GCC Release job runs as an advisory tier first. It joins the
  required gate only after it has a stable record, like other new tiers.
- Every test preset fails when it selects no tests, and an inventory check
  compares the registered test targets with the runnable tests CTest
  discovered, because a catalogue that mirrors CMake cannot see a target
  that runs nothing. Gates that run a filtered selection check that
  selection for each suite they depend on.
- Long steps in jobs outside the required gate time out a few minutes
  before their job does, so a hang arrives at the failure reporter as a
  failure. The reporter treats a run as superseded only when GitHub
  annotated its cancelled jobs as concurrency cancellations, not merely
  because a newer run exists.
- The current Pages workflow does not run on tag pushes. A dispatch from
  `main` resolves the tag to one commit that both the build and the branch
  writer use, and the writer runs in the Pages environment, so that
  environment's branch rule applies to this workflow's write as well as the
  deployment. A tag on an older commit still runs that commit's workflow,
  and a direct push can still update `gh-pages`; only repository rules
  close those paths.
- Conan consumers load the shipped native CMake config, which is the only
  definition that carries the C++20 usage requirement and the version rules.
