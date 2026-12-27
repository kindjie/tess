# Cloud bare-metal campaign runbook

Redesign section 8's cloud tier. Bare metal exists here for two things
the shared-runner pool cannot give: **hardware counters** and a **quiet
machine**. Nothing else justifies the price.

> **Runs to date.** A `c3-standard-4` validation run preceded the
> August 2 and 3 campaigns on a `c3-standard-192-metal`. The August 4
> run corrected the CPU masks and supersedes the earlier crossover
> estimate. See the
> [August campaign records](optimization-log-archive-2026-08-09.md)
> and [published results](../performance.md).
> Each new run needs explicit maintainer approval.

## Cost, and why this document is mostly about cleanup

| Machine | Price | Notes |
| --- | ---: | --- |
| `c3-standard-4` | ~$0.12 per sweep | The cheap tier, for cross-checks |
| `c3-standard-192-metal` | **~$10/hour** | Smallest x86 metal SKU GCE sells |

Single-threaded cases use little of the instance's 192 logical CPUs.
The scaling sweep uses up to 190 workers. At $10/hour, an uncapped
instance costs $80 over eight hours, $240 per day or $480 over 48 hours.

## Four independent cleanup mechanisms

Each mechanism covers different failures. Check for leftovers after
every run.

1. **GCE `--max-run-duration` with `--instance-termination-action=DELETE`.**
   Enforced by the platform, so it survives the driver being `kill -9`ed
   or the startup script dying.
   Default **90m** (~$15 worst case) against a 40-50m estimate. The
   clock starts when the instance reaches **RUNNING**, so this does not
   protect a resource that never boots — the reaper covers that case.
2. **The startup script requests deletion** on success or failure.
   It arms its exit trap after obtaining the instance name and zone.
3. **The driver** traps `INT` and `TERM` before creation and checks for
   a partially created instance if creation fails. After successful
   creation it disarms the trap so the run can outlive the driver.
4. **`reap_orphans.sh`** lists candidate instances and disks across zones.

`--boot-disk-auto-delete` matters as much as any of them: a deleted
instance can still leave a billing disk behind.

## The reaper, and why it exists

Start with a dry run across all zones.

```sh
tools/cloud/reap_orphans.sh --project=ID --older-than=120 --dry-run
```

Review both inventories before deleting anything. The age limit applies
only to instances labelled `tess-campaign=1`. An unreadable creation
time counts as 999,999 minutes old. Even a running instance can qualify.

The separate disk pass selects **every unattached disk whose name starts
with `tess-`** in the project, regardless of age or campaign label. It
runs even if you decline instance deletion. Use `--yes` only if every
selected instance and disk is disposable.

After the review, delete interactively. The script asks separately about
instances and disks:

```sh
tools/cloud/reap_orphans.sh --project=ID --older-than=120
```

`--yes` skips both prompts. It is refused unless `--older-than` is nonzero,
because age 0 would also select a running campaign.

A zero exit status means no listing or deletion failure was reported.
Dry runs and declined prompts can also return zero. Check the inventory
again after cleanup.

## Project

Reuses the existing benchmark project and bucket rather than creating
new ones. The project already has billing, the required APIs, the
`compute.vmExternalIpAccess` org-policy override, and — the item with
Console lead time — a granted `C3_CPUS` quota of 200, against the 192
this machine type needs. Verified 2026-08-02: no instances, no disks,
quota usage 0.

tess artifacts go under a `tess/` bucket prefix so they stay separate
from the other project's results. Billing is not separated; if that
becomes necessary, a distinct project means requesting the quota again.

## C3 bare-metal platform requirements

Not preferences; getting any wrong fails the create. Confirmed against
Google's bare-metal documentation:

| Requirement | Why |
| --- | --- |
| Hyperdisk boot disk | "Bare metal instances use only Hyperdisk storage" — `pd-balanced` is rejected |
| IDPF network interface | No hypervisor, so no gVNIC or VirtIO |
| `--maintenance-policy=TERMINATE` | Live migration unsupported |
| `--no-shielded-*` passed **explicitly** | Unavailable on C3 metal, and gcloud enables vTPM and integrity monitoring by default for Shielded-capable images like Ubuntu 24.04 — leaving them unset is not the same as disabling them |

`--max-run-duration` with `--instance-termination-action=DELETE` is
accepted for C3 metal on standard provisioning — confirmed by three
runs, all of which self-deleted before the cap was reached.

## Preflight

- `gcloud` authenticated: `gcloud auth list`
- Quota: `c3-standard-192-metal` needs `C3_CPUS >= 192` in the target
  region. Already granted in the reused project. A **fresh** project
  starts at 24 and needs a Console request, which has lead time.
- A results bucket in the same region.

## Running

```sh
# Prints the plan and creates nothing. Verified to issue no gcloud or
# gsutil calls at all -- checked by shimming both onto PATH and
# confirming an empty call log, and by comparing a full project
# inventory before and after.
tools/cloud/run_metal_bench.sh \
  --project=PROJECT --bucket=gs://BUCKET/tess --dry-run

tools/cloud/run_metal_bench.sh --project=PROJECT --bucket=gs://BUCKET/tess
```

Both scripts run on the bash 3.2 that macOS ships. That is not
incidental: the first versions used `mapfile` and `${VAR,,}`, both bash
4+, so the reaper exited 127 on the machine an operator would most
likely run it from — the safety net failing on the one host that
matters.

The driver prints the plan and the worst-case cost, then asks for
confirmation unless `--yes` is passed. Review the files before launch.
The archive includes tracked files with working-tree edits and all
non-ignored untracked files. The driver marks a dirty commit with
`-dirty`.

With `shasum` or `sha256sum` available, the driver supplies an archive
digest. The guest aborts on mismatch. Without either tool the run
continues and `machine.txt` records `source_sha256: unverified`. Check
for a recorded digest before publishing comparisons.

Instance names are tier-specific — `tess-metal-*` or `tess-vm-*` —
because the name lands in `host_name` inside the result JSON, and a
virtualized result carrying a "metal" name would be misread later.

## Validation run, 2026-08-02

A `c3-standard-4` run at ~$0.09 exercised this path end to end before
any metal spend: 24 minutes, exit 0, both binaries measured (184 and
177 benchmarks, 10 repetitions), self-deleted, no instances or disks
left, reaper clean.

It earned its cost immediately. The **first attempt failed before
creating anything**: `"${EMPTY[@]}"` is an unbound variable under
`set -u` in bash 3.2, which six review rounds across two independent
reviewers had not caught. The **PMU probe also proved itself** — it
detected `cycles='<not supported>'` on the virtualized guest, the exact
case where `perf stat` exits 0 while returning nothing usable.

What the validation did NOT cover, and what therefore runs for the
first time on the expensive machine: IDPF networking, Hyperdisk on the
metal SKU, `TERMINATE` maintenance, the duration-cap-plus-delete
combination on metal, the PMU-required abort path, and **the entire
counter-attribution pass**. If that pass fails, the timing data is
already uploaded per stage and remains usable.

## Monitoring a run

```sh
tools/cloud/watch_campaign.sh --project=PROJECT --bucket=gs://BUCKET/tess
tools/cloud/watch_campaign.sh --project=PROJECT \
  --bucket=gs://BUCKET/tess --once
tools/cloud/watch_campaign.sh --project=PROJECT \
  --bucket=gs://BUCKET/tess --serial
```

Read-only; creates and deletes nothing. It shows three signals because
they fail differently:

| Signal | Tells you |
| --- | --- |
| `status.txt` | The instance's own heartbeat, rewritten every 30s with the current stage |
| Instance list | Whether GCE still has it, and how long it has run |
| Serial console | Failures that happen before the startup script can upload anything |

Investigate stale heartbeats. Uploads can fail while work continues.
Match the run ID, instance and result prefix, then check instance state
and logs before stopping a run. The watcher can select the newest prefix
but show the serial console of the first listed instance.

To stop a run, use `reap_orphans.sh` without `--yes` and with an
`--older-than` value below the run's age. Confirm only if the instances
listed are the ones you mean to delete.

Stages include `installing packages`, `fetching source`, `building`,
`benchmarking`, `thread-scaling sweep`, `counter attribution` and
`finished` (with the exit code). Diagnostic runs report
`width-2 diagnostic`.

The stage is passed through a FILE, not a shell variable. `heartbeat &`
runs in a subshell with its own copy of the parent's variables, so a
variable would have stayed at its initial value and every heartbeat
would have reported `starting` for the entire run — verified directly
before fixing.

## Expected duration

About 40-50 minutes, dominated by benchmark execution rather than build.
Derived from the hosted main-branch bench job, the closest measured
analogue, which runs the same 10 repetitions:

| Step | Hosted runner |
| --- | ---: |
| Build (warm ccache) | 0:36 |
| Threshold gate run | 8:47 |
| Collect baselines | 27:20 |
| Total | **37:22** |

The metal build starts cold on 192 logical CPUs. Package installation
and a separate `perf stat` pass add time. The first metal run took
28 minutes. Allow another 15–45 minutes for the thread-scaling
sweep. The cap is 90 minutes.
Results upload per stage rather than in one batch at the end, so an
overrun still yields whatever completed.

## What the run captures, and why

Three passes, kept separate on purpose.

**Timing pass** — both binaries, 10 repetitions, unwrapped. No published
timing comes from a process running under `perf`, so instrumentation
cannot contaminate the numbers this campaign exists to produce.

**Thread-scaling sweep** — `tess_bench_thread_scaling` registers one
serial case and eleven pool widths for each of seven workloads. Each
of the 77 processes measures one width and its matching serial baseline
for 20 repetitions under `numactl --interleave=all`.

**Counter pass** — one filtered `perf stat` per benchmark, anchored so
`^fields/goalset_build_1$` matches exactly that benchmark and not the
`_16` and `_256` variants. The default filter selects nine cases. It
omits `fields/goalset_build_16_512x512`, `fields/cache_scan_entries_8`
and `fields/cache_scan_entries_128`. Check the registrations before
claiming full coverage.

The PMU probe checks the counter VALUES, not `perf stat`'s exit status.
perf returns 0 when the events open but report `<not counted>` or
`<not supported>`; only a hard permission error is nonzero. Since this
gate is the sole protection for the run's value, trusting the exit
status would let it pass on a machine with no usable counters and
surface 45 paid minutes later as empty rows.

Each counter run also writes `--benchmark_out` and the row is only
accepted if the benchmark name appears in it. A filter matching nothing
exits 0 and perf succeeds, so the row would otherwise carry real
numeric counters — of process startup — attributed to a benchmark that
never ran.
Hardware counters are the whole reason this tier costs what it does;
finding out afterwards that they were unavailable means having paid for
timings a cheap shared VM could have produced. `perf` comes from a
kernel-matched package — `linux-tools-generic` does NOT match the GCE
kernel, and `linux-tools-common` alone provides a wrapper that errors —
so the install tries the exact kernel first, then the GCE flavour.

The ordinary timing and counter passes run without CPU pinning.

### The thread-scaling sweep

`tess_bench_thread_scaling` is a separate binary, and that is the whole
mechanism rather than a packaging preference. Four call sites run
`tess_bench` with no `--benchmark_filter` — the weekly coverage job, the
paired-base comparison, the workload-matrix drift check, and this
campaign's own timing pass. A 190-worker sweep registered in `tess_bench`
would build 190-thread pools on four-core runners and would run twice per
campaign. Negative filters at four sites fail open; a separate binary
does not.

`numactl --interleave=all` is not optional. `AlwaysResidentWorld`
allocates and zero-fills every page on its constructing thread, so under
default first-touch placement the 32 MiB world lands on one of the four
NUMA nodes and every worker beyond that node measures remote access
rather than the executor. If `numactl` is missing the sweep still runs,
but the run is marked failed and the result is not publishable as a
scaling curve.

**Memory placement alone was not enough.** The 2026-08-03 campaign had
interleaving and still could not publish a curve: CVs of 16–33% above 32
workers, with repetitions splitting into discrete modes rather than
scattering. `chunk_compute/4` sat at either 3.94× or 3.01× depending on
whether the kernel gave its four workers four separate physical cores or
let two of them share one core's SMT threads. Averaging that lottery does
not produce a curve.

Each scaling process shares one CPU mask set with `taskset`.
`tools/cloud/sweep_cpu_plan.py` selects physical cores in NUMA node
order. Threads can move freely within the mask.

**The mask holds N+1 CPUs.** The pool runs N workers *and* a dispatching
thread, and confining all of them to N CPUs drops the measurement into a
distinct slow mode — 65% efficiency at width 2 against 100% with one
more CPU, and CV 5.91% against 0.11%. It was entered on every repetition
for adjacent cores and intermittently for masks spanning a node or
socket, so it is a mode mixture rather than a level shift, and a median
alone hides it. The planner adds an SMT sibling on a selected core
when possible to keep the mask within the same NUMA nodes. Each process
measures its serial baseline under the same mask.

That pairing has to survive the merge. The per-point JSONs are combined
into the single `tess_bench_thread_scaling.json` the analysis expects,
and the merge **stamps every record with the process it came from**
(`tess_run_group`); the report groups on that tag, not on the file it
read. Without the tag the merge silently undid the pairing — all eleven
serial runs for a workload became one indistinguishable pool and every
width fell back to a cross-process baseline, which is precisely the
confounding the pinning exists to remove. The per-point files are also
uploaded as `sweep-per-point.tar.gz`, because once the instance is
deleted nothing can reconstruct them.

**What the worker counts mean.** On the recorded topology, the 24-worker
mask stays within NUMA node 0 and the 48-worker mask within socket 0.
Width 96 allows every physical core plus one SMT sibling. Width 190
allows every core plus 95 siblings.
`--interleave=all` spreads the world across all four nodes regardless —
so at 24 workers roughly three quarters of the memory is remote by
construction. That is deliberate: interleaving gives every width the same
memory-latency profile, which is what makes the widths comparable to each
other. The cost is that a genuine NUMA-locality knee cannot appear in
this curve; knees that do appear are SMT or bandwidth, not locality.
Measuring locality would need `--membind` following the pinned nodes,
which is a different experiment and not this one.

The **frequency governor** is set to `performance` before measuring. The
2026-08-03 run recorded `CPU(s) scaling MHz: 21%` against an 800–3800 MHz
range, and its counter pass measured single-thread effective clocks from
2.35 to 3.79 GHz across benchmarks minutes apart on an idle machine. A
benchmark clocked at 62% of another's rate cannot be compared against it,
and no number of repetitions repairs that. Turbo is deliberately left on
— adopters run with turbo on, and the goal is a stable clock rather than
an artificially low one. Both the achieved governor and the turbo state
are recorded in `machine.txt`, because the failure that matters is not
knowing.

A governor that is not `performance` **counts as a sweep failure**, the
same as a missing `taskset` or `numactl`. An uncontrolled clock
invalidates a curve just as surely as uncontrolled placement, and a
warning buried in `machine.txt` is not a control. The validation tier
trips this deliberately: a GCE VM exposes no `cpufreq` at all, which is
itself worth knowing — it means the validation run can exercise every
mechanical path but cannot prove the governor works, and only bare metal
can.

20 repetitions rather than 10, because this pass produces a curve and a
curve needs per-point dispersion tight enough to distinguish a knee from
noise. `tools/thread_scaling_report.py` runs **on the machine that
produced the data**, uploading `thread-scaling-report.md` next to the
JSON. It refuses to call a sweep publishable when any point exceeds 5%
CV, when the serial baseline — the denominator of every speedup —
exceeds it, when a point has fewer than three repetitions, when a
workload or a worker count is missing, or when a speedup exceeds what
the quantization ceiling allows.

That verdict is deliberately **not** part of the campaign's exit status.
"Too noisy to publish as a curve" is a judgement about the data, not a
failure of the run; the JSON is still worth having, and folding it in
would blur it into the failures that mean something actually broke.

The sweep runs under `timeout`. Google Benchmark has no internal cap, so
a pool that deadlocked at an untested width would otherwise run until
GCE deletes the instance at the duration cap — and since the JSON is
written at process exit, that would lose the sweep entirely while still
being billed for it.

Every speedup carries a 95% percentile bootstrap interval, resampling
both the serial and pool repetitions and dividing, because the
uncertainty of a ratio is not the uncertainty of either half. Those
intervals are shown for scale only. The `vs serial` verdict is read off
a two-sided bootstrap p-value, **Holm-corrected across every pool
comparison in the artifact**, because the crossover is read across
workloads rather than within one table.

That correction is not ceremonial. On the 2026-08-03 data the point that
appeared to fix the lower end of the crossover, `partial_fill_64` at two
workers, had a marginal interval of 0.91–0.99 — apparently decisive — and
an adjusted p of 0.090, which is not. The corrected bracket rests on
different points than the uncorrected one did.

A p-value rather than a corrected interval because correcting a
percentile bootstrap for 77 comparisons would need the 0.03rd percentile
of the resample distribution, a quantile 20 repetitions cannot support
however many resamples are drawn.

The intervals describe repetition noise only. Benchmark order is not
randomised against the worker axis: Google Benchmark runs all
repetitions of a point consecutively, and points are registered in
increasing worker order, so a smooth thermal or frequency drift could
imitate a worker-count trend while every within-point CV stays low.
Registration is workload-major, which gives a usable cross-check — the
worker axis is traversed seven times, so drift aliasing should show up
as knee positions that disagree between workloads.

The report prints the pool's quantization ceiling beside every
measurement. The pool claims runs of
`stride = max(1, chunks / (workers * 4))` chunks, so the reachable
speedup is capped below the worker count at most widths, and as a
fraction of the workers asked for that cap sawtooths: 100% at 32 and 64
workers, 81% at 48 in between, 86% at 190. Growing the world does not
smooth this out — the stride grows with it. Without the ceiling in the
same row, the dip at 48 reads as a hardware knee.

Speedup is against `SerialPhaseExecutor` at the same world size, never
against the one-worker pool, which still pays dispatch and a thread
handoff; on a dev box it measured 10% *faster* than serial on
`chunk_fill`, so the two are not interchangeable.

## Results

Results go to `<bucket-argument>/campaigns/<run-id>/`, or
`gs://BUCKET/tess/campaigns/<run-id>/` in the example. They include
per-binary benchmark JSON (including `tess_bench_thread_scaling.json`),
`machine.txt` (full `lscpu` output, toolchain and sweep memory policy),
`perf-per-benchmark.csv`, the raw `perf-raw-*.csv` files and
`campaign.log`.

Uploads happen per stage with one retry, and failures are counted — the
script reports results as INCOMPLETE rather than printing a blanket
success after a warning.

Machine details are appropriate in that private bucket. They are **not**
appropriate on the public benchmark data branch, whose publisher strips
host names and absolute paths — see `tools/publish_benchmark_data.py`.

**The sanitiser only covers Google Benchmark JSON.** `campaign.log`,
`machine.txt` and the perf CSVs pass through it untouched, so they must
never be hand-copied to the public branch. The startup script no longer
logs the bucket URI (it logs the run id), which removed the only
credential-adjacent identifier the first campaign produced; the
instance name still appears as `host_name` inside the JSON, and that is
exactly what the publisher strips.

## Discrepancy found in the reference project

Worth knowing before trusting its runbook: `docs/gcp/README.md` there
states the instance is created with `--no-address` and has no public IP,
while `scripts/run_gcp_bench.sh` creates it *with* one and explains why
(apt and GCS egress, no Private Google Access on the subnet, Cloud NAT
not worth an always-on cost). **The script is the accurate one.**

The campaign may use a public IP for outbound access. Check the effective
project network and firewall rules before launch. The driver neither
checks inbound reachability nor enforces a firewall policy.
