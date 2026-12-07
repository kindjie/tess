#!/usr/bin/env bash
# Downloads the trailing main-branch benchmark baseline artifacts into
# trailing/<run id>/. GITHUB_REPOSITORY is the runner's default variable, equal
# to github.repository; GH_TOKEN authenticates gh.
#
# Run by the change-point job in .github/workflows/ci.yml (step "Download
# trailing baseline artifacts") from the repository root, with that step's
# environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

mkdir -p trailing
gh api \
  "repos/$GITHUB_REPOSITORY/actions/artifacts?per_page=100" \
  --paginate \
  --jq '.artifacts[]
        | select(.name | startswith("benchmark-baselines-"))
        | select(.expired == false)
        | select(.workflow_run.head_branch == "main")
        | select(.workflow_run.repository_id
                 == .workflow_run.head_repository_id)
        | "\(.id) \(.workflow_run.id)"' \
  | head -60 \
  | while read -r artifact_id run_id; do
      dir="trailing/$run_id"
      [ -d "$dir" ] && continue
      mkdir -p "$dir"
      gh api \
        "repos/$GITHUB_REPOSITORY/actions/artifacts/$artifact_id/zip" \
        > "$dir/a.zip" || { rm -rf "$dir"; continue; }
      unzip -qo "$dir/a.zip" -d "$dir" && rm "$dir/a.zip"
    done
find trailing -mindepth 1 -maxdepth 1 -type d | wc -l
