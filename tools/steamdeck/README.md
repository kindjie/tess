# Developing and testing `tess` for Steam Deck from an ARM64 macOS host

`tess` is a headless, header-only C++20 library. An Apple Silicon host is ARM64;
the Steam Deck is x86_64 (Zen 2). Binaries do not cross that architecture gap,
so this workflow **builds for x86_64 inside a Steam Runtime SDK
container** — the environment Valve recommends for native Linux games — and run
on the Deck for hardware-accurate benchmarks and on-device validation.

```
macOS (ARM64)                                   Steam Deck (x86_64 Zen 2)
  source changes ──▶ steamrt4 SDK container         podman run steamrt4 SDK
                     (amd64, Rosetta): clang        (native): ./tess_bench
                     cmake + ctest  ───rsync binaries───▶  real hardware
```

Same SDK image on both sides ⇒ identical ABI.

## Quickstart

Everything runs through one command — **`tools/steamdeck/deck`** (`deck help`
lists all; `deck doctor` checks prerequisites).

**1. Set up (once).** On the Deck (Desktop Mode → Konsole) enable SSH:
```sh
passwd && sudo systemctl enable --now sshd
```
Then on the development host:
```sh
tools/steamdeck/deck setup        # Docker/Rosetta check, build image, start container
tools/steamdeck/deck deck-setup   # find the Deck on the LAN, install ssh key + alias
tools/steamdeck/deck doctor       # confirm everything is ✓
```

`deck-setup` never installs the SSH key blindly: it prints the discovered
host's SSH key fingerprint (via `ssh-keyscan`) and asks for interactive
confirmation before running `ssh-copy-id`; the confirmed key is pinned in
`~/.ssh/known_hosts`. Key enrollment and the post-install probe connect
directly to `deck@<confirmed-ip>` with `-F /dev/null`, the explicit identity,
and strict checking against that pinned file; the convenience alias cannot
redirect setup. The command also validates the effective `Host deck`
destination, user, identity, host-key policy, and proxy settings with `ssh -G`
before installing the key, so later workflow commands cannot inherit an
unsafe alias. A host that does not report SteamOS is rejected with cleanup
instructions. Setup refuses to run non-interactively.

**2. Develop on the host with x86_64 parity:**
```sh
tools/steamdeck/deck watch        # rebuild + ctest on every save   (or: deck test)
```

**3. Benchmark on the device:**

Reserve a dedicated directory on the Deck. Each `deck bench` run mirrors
the entire preset build directory into `~/tess-bench/` and **deletes files
absent from the local build**. To use another directory, set `DECK_DIR`
relative to the Deck user's home. Keep results and unrelated files elsewhere.

```sh
tools/steamdeck/deck bench --pin  # ship to the Deck, run on real Zen 2 hardware

# Select another benchmark binary; --pin applies to it too.
BENCH_BIN=tess_bench_diagnostics tools/steamdeck/deck bench --pin
```

The maintenance promotion campaign has a stricter two-step route. Staging is
local-only and produces an immutable checksum bundle; each later device command
pins the governor around the entire calibration or candidate phase:

```sh
tools/steamdeck/deck campaign stage <empty-bundle-dir>
tools/steamdeck/deck campaign run \
  <bundle-dir> calibration <new-run-id> <empty-results-dir>
tools/steamdeck/deck campaign run \
  <bundle-dir> candidate <same-run-id> <same-results-dir>
```

See the
[maintenance promotion protocol](../../docs/planning/maintenance-promotion-campaign.md)
for the frozen matrix, identity checks, stop rules, and retained artifacts.

The advisory path-strategy characterization has a separate bundle so its
capacity cells never join routine benchmark or promotion gates:

```sh
tools/steamdeck/deck path-campaign stage <empty-bundle-dir>
tools/steamdeck/deck path-campaign run \
  <bundle-dir> <run-id> <empty-results-dir>
```

Staging builds only `tess_bench_path_strategy_crossover` in the pinned
steamrt4 image, requires a clean publication commit, and hashes the SDK/image
identity, binary, source, controller, and remote runner.
The device run verifies that inventory, requires external power, pins the CPU
governors across both phases, checkpoints results on-device, restores every
governor on exit, retrieves the results even after failure, and verifies their
checksums.

The benchmark command builds only the selected binary and defaults to one
compiler job because the amd64 Steam Runtime is commonly emulated inside a
memory-limited Docker Desktop VM. Set `TESS_STEAMRT_BUILD_JOBS=N` deliberately
when the host has enough Docker memory for more parallel compiler processes.

The controlled 2026-08-06 handheld campaign ran the main, diagnostics, and
thread-scaling binaries built this way. Its adopter-facing results and limits
are in [`docs/performance.md`](../../docs/performance.md#steam-deck-baseline),
with the full experimental record in the optimization log. The published
scaling points additionally use `taskset`: widths through four occupy distinct
physical cores, while width eight uses all logical CPUs. Do not compare an
unpinned local run directly with that baseline.

The rest of this document explains what those steps do and why.

## Why these choices

- **Container, not cross-compiler.** Valve: "build within a Steam Runtime
  container" so host libraries do not leak into the binary. Beats maintaining a
  hand-built cross-GCC + sysroot on Apple Silicon.
- **steamrt4 (Debian 13).** Recommended for new native Linux games; ships
  CMake 3.31 (≥ 3.25) and Clang 19 / GCC 14, so `tess` builds unmodified.
  `sniper` (Debian 11) would need a newer CMake installed.
- **Clang, not GCC.** The Steam Runtime pins glibc + libstdc++, not the
  compiler. Clang matches `tess` CI and defaults to `-stdlib=libstdc++` (the
  runtime's C++ library), so binaries stay compatible. **Do not use `libc++`**
  unless you statically bundle it. (Also sidesteps the GCC perf regression.)
- **Rosetta.** amd64 emulation on Apple Silicon is ~20% slower than native
  (QEMU is ~85% slower). Fine for this small test suite. Enable in Docker
  Desktop → Settings → General → "Use Rosetta for x86/amd64 emulation".

## One-time setup

### macOS
1. Docker Desktop → enable Rosetta for amd64 (above). Default-on for macOS ≥14.1.
2. `brew install watchexec` for optional save-triggered rebuilds.
3. `docker pull --platform linux/amd64 registry.gitlab.steamos.cloud/steamrt/steamrt4/sdk@sha256:584939ebd7d2f1eec719e771fdde4ae3bd469ee741c783abb7fe812ddaaf3ee4`
   — verify the current manifest digest at
   <https://gitlab.steamos.cloud/steamrt/steamrt4/sdk>
   (override with `TESS_STEAMRT_IMAGE=…` / build-arg `STEAMRT_IMAGE`). The
   setup command always re-evaluates the cached image build, so changing this
   override replaces a local build tag that used a different base.
   Every `deck test`, `watch`, `asan`, and `bench` invocation also checks the
   running container's recorded SDK image and recreates the container when the
   requested override differs.

### Steam Deck (Desktop Mode → Konsole)
1. `passwd` (set a sudo password), then `sudo systemctl enable --now sshd`.
   SteamOS root is immutable; `/etc` changes can be reset by a major OS update —
   re-run if SSH stops working afterward. `/home` persists.
2. `ip addr` → note the LAN IP. On the development host, run
   `tools/steamdeck/deck deck-setup <ip>`. It verifies the host key, creates or
   validates the `Host deck` alias, and only then installs the SSH key. Prefer
   the IP over the `steamdeck` mDNS name (it drops on sleep).
3. Get the SDK image onto the Deck (podman is preinstalled on SteamOS ≥3.5):
   `podman pull registry.gitlab.steamos.cloud/steamrt/steamrt4/sdk@sha256:584939ebd7d2f1eec719e771fdde4ae3bd469ee741c783abb7fe812ddaaf3ee4`,
   or transfer it with
   `docker save tess-steamrt4:local | ssh deck podman load`. The transferred
   wrapper has a local-only tag, so select it explicitly when running the
   benchmark in a container:
   ```sh
   tools/steamdeck/container-up.sh linux-bench
   USE_CONTAINER=1 TESS_STEAMRT_IMAGE=tess-steamrt4:local \
     tools/steamdeck/deck-bench.sh
   ```

## Daily use

```sh
# Start the build container (prepares the pinned SDK image wrapper).
tools/steamdeck/container-up.sh              # configures linux-dev

# Inner loop — rebuild + test in the container on every save (x86_64 parity):
watchexec -e cc,h,hpp,cpp,cmake,json -- \
  docker exec tess-rt sh -c 'cmake --build --preset linux-dev && ctest --preset linux-dev'

# Sanitizers (fork-join executor under ASan/UBSan on x86_64):
tools/steamdeck/container-up.sh linux-asan
docker exec tess-rt sh -c 'cmake --build --preset linux-asan && ctest --preset linux-asan'

# On-device benchmark on the real Zen 2 APU (runs directly on stock SteamOS):
DECK_HOST=deck tools/steamdeck/deck bench

# Request the performance governor. Enter the Deck password at the sudo prompt.
DECK_HOST=deck tools/steamdeck/deck bench --pin
```

`deck bench` runs directly on SteamOS by default. After pinning, the helper
attempts to restore CPU 0's original governor across all CPUs on exit or
interruption. It falls back to `schedutil` if the original setting is
unknown. Check for restoration warnings. The controlled campaigns verify
each CPU separately. `USE_CONTAINER=1` runs inside the SDK image on the Deck
and ignores `--pin`.

`build/linux-*` is separate from the native macOS `build/dev` etc. (the
`linux-*` presets in `CMakePresets.json` inherit the base presets but land
in their own binary dirs), so container and native builds never clobber each
other. Both trees are git-ignored via `build/`.

### A shared Deck
When several people or agents share one Deck, an optional `steamos`
device-lease command keeps an advisory lease on it. With `steamos` installed,
`deck bench` and the `campaign run` / `path-campaign run` commands refuse
unless you hold that lease: run `steamos lease take 'tess bench'` first and
`steamos lease release`
afterwards. `DECK_LEASE_DEVICE` names the device in `steamos`'s configuration;
`DECK_LEASE=off` skips the check. Without `steamos` nothing changes, and
when `steamos` cannot check (not configured, or the Deck is unreachable) the
command warns and continues. Calling
`deck-bench.sh` directly bypasses the check, so prefer `deck bench` on a
shared Deck.

### On-device correctness parity (optional)
Transfer a clean source checkout to a dedicated `~/tess-src` on the Deck.
CTest registrations include source and build paths. Configure, build and
test in the same mount. Set `sdk_image` to the pinned SDK image or the
transferred wrapper, then run on the Deck:

```sh
podman run --rm -v "$HOME/tess-src:/src" -w /src "$sdk_image" \
  sh -c 'cmake --preset linux-dev &&
         cmake --build --preset linux-dev &&
         ctest --preset linux-dev --output-on-failure'
```

## Alternative: build on the Deck (skip emulation)
The Deck runs the SDK container natively, so you can rsync **source** and build
there instead — faster than emulated local builds, at the cost of compiling on
the Deck. The documented default builds on the host; switch when emulated
builds are too slow.

## Files
- `CMakePresets.json` (repo root) — adds tracked `linux-dev` / `linux-asan` /
  `linux-bench` presets (clang, separate `build/linux-*` dirs) alongside the
  existing presets.
- `deck` — the entrypoint: `setup`, `deck-setup`, `doctor`, `test`, `watch`,
  `asan`, `bench`, `campaign`, `path-campaign`. Run `deck help` for details.
  The development commands configure their own presets (`bench` →
  `linux-bench`, `test` and `watch` → `linux-dev`, `asan` → `linux-asan`).
  Override with `DECK_PRESET=<preset>`.
- `Dockerfile` — immutable steamrt4 SDK wrapper using its bundled Clang 19.
- `container-up.sh` — start/refresh the local build container.
- `deck-bench.sh` — build the `BENCH_BIN` target locally with bounded
  parallelism, mirror the build with `rsync --delete`, and run on the Deck.
- `deck-run-pinned.sh` — request the performance governor in direct mode
  and attempt to restore CPU 0's setting across CPUs on exit.
- `deck-path-strategy-campaign.sh` — stage and transfer the path-strategy
  benchmark bundle.
- `deck-run-path-strategy-campaign.sh` — run the controlled comparison and
  capacity sweep on the Deck.
- `deck-maintenance-campaign.sh` — creates the exact local evidence bundle or
  transfers it after a fresh doctor check and retrieves phase artifacts.
- `deck-run-maintenance-campaign.sh` — verifies the bundle and pins/restores
  every CPU once around a complete calibration or candidate phase.
