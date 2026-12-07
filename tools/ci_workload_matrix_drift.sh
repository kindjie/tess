#!/usr/bin/env bash
# Lists the compiled benchmark registrations and checks them against
# bench/workload-matrix.json.
#
# The compiled registration union is authoritative (section 4.5).
# Listing the two campaign-only binaries keeps their registrations from
# rotting without executing costly thread or capacity sweeps. CTest runs
# only the crossover binary's smallest correctness cells. The source
# scan catches malformed assembled lab names before analysis.
#
# Run by the bench job in .github/workflows/ci.yml (step "Workload-matrix drift
# check") from the repository root, with that step's environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

./build/bench/bench/tess_bench --benchmark_list_tests \
  > build/bench/registrations-main.txt
./build/bench/bench/tess_bench_diagnostics \
  --benchmark_list_tests \
  > build/bench/registrations-diagnostics.txt
./build/bench/bench/tess_bench_thread_scaling \
  --benchmark_list_tests \
  > build/bench/registrations-thread-scaling.txt
./build/bench/bench/tess_bench_path_strategy_crossover \
  --benchmark_list_tests \
  > build/bench/registrations-path-strategy-crossover.txt
python3 tools/check_workload_matrix.py \
  --catalog bench/workload-matrix.json \
  --registrations build/bench/registrations-main.txt \
  --registrations build/bench/registrations-diagnostics.txt \
  --registrations build/bench/registrations-thread-scaling.txt \
  --registrations \
    build/bench/registrations-path-strategy-crossover.txt \
  --bench-sources bench
