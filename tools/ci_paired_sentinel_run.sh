#!/usr/bin/env bash
# Interleaves the base and head sentinel benchmarks in shadow mode and appends
# the summary to the step summary, keeping the tool's exit status.
#
# Run by the paired-bench job in .github/workflows/ci.yml (step "Paired
# sentinel run (shadow)") from the repository root, with that step's
# environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

status=0
python3 tools/paired_bench.py \
  --base-binary \
    "$(dirname "$GITHUB_WORKSPACE")/paired-base/build/bench-only/bench/tess_bench" \
  --head-binary build/bench-only/bench/tess_bench \
  --sentinels bench/sentinels.json \
  --mode shadow \
  --summary paired-summary.md \
  --json paired-report.json || status=$?
[ -f paired-summary.md ] && \
  cat paired-summary.md >> "$GITHUB_STEP_SUMMARY"
exit "$status"
