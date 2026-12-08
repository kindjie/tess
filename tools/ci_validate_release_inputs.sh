#!/usr/bin/env bash
# Writes release_mode and tested_sha to GITHUB_OUTPUT. With no release inputs
# this is an ordinary run; otherwise the ref, version and SHA must all be
# supplied and must match the dispatch, the workflow commit, the checkout and
# cmake/tess-version.cmake. Needs DISPATCH_REF, EVENT_SHA, RELEASE_REF,
# EXPECTED_VERSION, EXPECTED_SHA and WORKFLOW_SHA.
#
# Run by the changes job in .github/workflows/ci.yml (step "Validate release
# inputs and checked-out identity") from the repository root, with that step's
# environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

supplied=0
[ -n "$RELEASE_REF" ] && supplied=$((supplied + 1))
[ -n "$EXPECTED_VERSION" ] && supplied=$((supplied + 1))
[ -n "$EXPECTED_SHA" ] && supplied=$((supplied + 1))
actual_sha="$(git rev-parse HEAD)"
if [ "$supplied" -eq 0 ]; then
  echo "release_mode=false" >> "$GITHUB_OUTPUT"
  echo "tested_sha=$actual_sha" >> "$GITHUB_OUTPUT"
  exit 0
fi
if [ "$supplied" -ne 3 ]; then
  echo "release mode requires ref, expected_version, and expected_sha" >&2
  exit 1
fi
test "$RELEASE_REF" = "$DISPATCH_REF"
test "$EVENT_SHA" = "$EXPECTED_SHA"
test "$WORKFLOW_SHA" = "$EXPECTED_SHA"
test "$actual_sha" = "$EXPECTED_SHA"
version="$(sed -n 's/^set(TESS_VERSION \([^)]*\))$/\1/p' \
  cmake/tess-version.cmake)"
prerelease="$(sed -n \
  's/^set(TESS_VERSION_PRERELEASE "\([^"]*\)")$/\1/p' \
  cmake/tess-version.cmake)"
[ -z "$prerelease" ] || version="$version-$prerelease"
test "$version" = "$EXPECTED_VERSION"
echo "release_mode=true" >> "$GITHUB_OUTPUT"
echo "tested_sha=$actual_sha" >> "$GITHUB_OUTPUT"
