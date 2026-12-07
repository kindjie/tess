#!/usr/bin/env bash
# Asserts that CMake attached the pre-push selection labels to the discovered
# tests of the dev build, and writes build/dev/ctest-labels.json for the
# catalogue check that follows.
#
# The pre-push hook selects tests by these labels (redesign
# section 6); this asserts CMake actually attached them where a
# configured build exists.
#
# Run by the dev job in .github/workflows/ci.yml (step "Verify pre-push label
# propagation") from the repository root, with that step's environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

ctest --test-dir build/dev --show-only=json-v1 \
  > build/dev/ctest-labels.json
python3 - <<'EOF'
import json
payload = json.load(open("build/dev/ctest-labels.json"))
seen = set()
path_labels = set()
for test in payload["tests"]:
  props = {p["name"]: p.get("value")
           for p in test.get("properties", [])}
  labels = set()
  for entry in props.get("LABELS") or []:
    labels |= set(entry.split(";"))
  seen |= labels
  if "target:tess_path_test" in labels:
    path_labels |= labels
assert "prepush:always" in seen, seen
assert {"subsystem:path", "target:tess_path_test"} <= \
  path_labels, path_labels
print(f"{len(seen)} distinct labels propagated")
EOF
