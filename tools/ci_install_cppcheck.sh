#!/usr/bin/env bash
# Builds the pinned cppcheck release from its checksummed source archive and
# puts it on GITHUB_PATH. Needs CPPCHECK_SHA256.
#
# Run by the quality job in .github/workflows/ci.yml (step "Install cppcheck
# 2.21.0") from the repository root, with that step's environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

archive="$RUNNER_TEMP/cppcheck-2.21.0.tar.gz"
curl -fsSL \
  https://github.com/danmar/cppcheck/archive/refs/tags/2.21.0.tar.gz \
  -o "$archive"
echo "$CPPCHECK_SHA256  $archive" | sha256sum --check
tar -xzf "$archive" -C "$RUNNER_TEMP"
cmake \
  -S "$RUNNER_TEMP/cppcheck-2.21.0" \
  -B "$RUNNER_TEMP/cppcheck-build" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF \
  -DUSE_MATCHCOMPILER=Off
cmake --build "$RUNNER_TEMP/cppcheck-build" \
  --target cppcheck --parallel 2
echo "$RUNNER_TEMP/cppcheck-build/bin" >> "$GITHUB_PATH"
