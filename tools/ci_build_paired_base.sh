#!/usr/bin/env bash
# Builds the pull request base's tess_bench in a worktree beside the workspace.
# Needs PR_BASE_SHA.
#
# Explicit flags rather than the preset: the base commit may
# predate bench-only. The worktree lives beside the workspace so
# CCACHE_BASEDIR covers both checkouts.
#
# Run by the paired-bench job in .github/workflows/ci.yml (step "Build base
# sentinel binary") from the repository root, with that step's environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

base_dir="$(dirname "$GITHUB_WORKSPACE")/paired-base"
git worktree add "$base_dir" "$PR_BASE_SHA"
# The build directory mirrors the head's build/bench-only depth
# so ccache's base_dir path rewriting yields identical keys.
cmake -S "$base_dir" -B "$base_dir/build/bench-only" \
  -DCMAKE_BUILD_TYPE=Release \
  -DTESS_BUILD_TESTING=OFF \
  -DTESS_BUILD_EXAMPLES=OFF \
  -DTESS_BUILD_BENCHMARKS=ON \
  -DTESS_ENABLE_WARNINGS=ON \
  -DTESS_ENABLE_ENTT=ON \
  -DTESS_ENABLE_FLECS=ON \
  -DTESS_WARNINGS_AS_ERRORS=ON
cmake --build "$base_dir/build/bench-only" --target tess_bench
ccache -s
