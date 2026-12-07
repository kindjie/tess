#!/usr/bin/env bash
# Saves this run's job list and the log of every successful job for the release
# evidence artifact. GH_TOKEN authenticates gh.
#
# Run by the release-evidence job in .github/workflows/ci.yml (step "Capture
# completed job logs") from the repository root, with that step's environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

mkdir -p release-job-logs
jobs_url="repos/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID/jobs"
gh api --paginate --slurp "$jobs_url?per_page=100" \
  > release-jobs-pages.json
python3 - <<'PY' > release-completed-jobs.txt
import json
from pathlib import Path

pages = json.loads(
    Path("release-jobs-pages.json").read_text(encoding="utf-8")
)
for page in pages:
  for job in page["jobs"]:
    if (
        job["status"] == "completed"
        and job["conclusion"] == "success"
    ):
      print(job["id"])
PY
while IFS= read -r job_id; do
  gh api --allow-escape-sequences \
    "repos/$GITHUB_REPOSITORY/actions/jobs/$job_id/logs" \
    > "release-job-logs/$job_id.log"
done < release-completed-jobs.txt
