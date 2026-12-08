#!/usr/bin/env python3
"""Write release-evidence.json for a release-mode CI run.

Run by .github/workflows/ci.yml, job release-evidence, step "Write
release evidence", from the repository root. Reads TESTED_SHA,
EXPECTED_VERSION, NEEDS_JSON and WORKFLOW_RUN_URL from that step's
environment and the files the previous step captured.
"""

import hashlib
import json
import os
from pathlib import Path

manifests = sorted(
    str(path) for path in Path("compatibility").glob("*/manifest.json")
)
pages = json.loads(
    Path("release-jobs-pages.json").read_text(encoding="utf-8")
)
jobs = {
    str(job["id"]): job
    for page in pages
    for job in page["jobs"]
}
observed_logs = {}
for path in sorted(Path("release-job-logs").glob("*.log")):
  job_id = path.stem
  observed_logs[job_id] = {
      "job": jobs[job_id]["name"],
      "path": str(path),
      "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
  }
payload = {
    "tested_sha": os.environ["TESTED_SHA"],
    "expected_version": os.environ["EXPECTED_VERSION"],
    "tool_version_evidence": {
        "bundled_job_logs": observed_logs,
        "workflow_run_url": os.environ["WORKFLOW_RUN_URL"],
        "expected_and_pinned": {
            "cmake_floor": "3.25.3",
            "conan": "2.31.1",
            "gcc_floor": "12",
            "clang_floor": "16",
            "xcode_floor": "16.0",
            "msvc_floor": "19.44",
            "clang_tidy": "18",
            "vcpkg_commit": (
                "d015e31e90838a4c9dfa3eed45979bc70d9357fc"
            ),
        },
    },
    "compatibility_snapshots": manifests,
    "gates": {
        name: value["result"]
        for name, value in json.loads(os.environ["NEEDS_JSON"]).items()
    },
}
Path("release-evidence.json").write_text(
    json.dumps(payload, indent=2) + "\n", encoding="utf-8"
)
