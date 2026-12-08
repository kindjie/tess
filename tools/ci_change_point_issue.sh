#!/usr/bin/env bash
# Acts on the verdict in change-point.json: files or extends the rolling perf-
# change-point issue for suspects, fails on a missing current run or an unknown
# verdict, and otherwise takes no issue action.
#
# Run by the change-point job in .github/workflows/ci.yml (step "File or update
# the perf-change-point issue") from the repository root, with that step's
# environment.
# Plain `set -e` matches the workflow's default `bash -e` run shell; review
# every pipeline before adding -u or pipefail.
set -e

verdict=$(python3 -c \
  "import json; print(json.load(open('change-point.json'))['verdict'])")
case "$verdict" in
  suspects)
    ;;
  partial)
    echo "::warning::change-point verdict is partial; see summary"
    exit 0
    ;;
  current-missing)
    echo "::error::change-point: run $GITHUB_RUN_ID left no" \
      "usable baseline artifact; this push was not analysed"
    exit 1
    ;;
  clean|insufficient-history|no-data|series-break|newest-unusable)
    echo "verdict: $verdict — no issue action"
    exit 0
    ;;
  *)
    echo "::error::unknown change-point verdict: ${verdict:-<empty>}"
    exit 1
    ;;
esac
marker="<!-- perf-change-point:${GITHUB_RUN_ID} -->"
printf '%s\n\n' "$marker" > issue-body.md
cat change-point.md >> issue-body.md
gh label create perf-change-point \
  --repo "$GITHUB_REPOSITORY" \
  --description "Automated sustained benchmark shift suspicion" \
  --color D93F0B --force
existing=$(gh issue list --repo "$GITHUB_REPOSITORY" \
  --label perf-change-point --state open \
  --json number --jq '.[0].number // empty')
if [ -n "$existing" ]; then
  if gh issue view "$existing" --repo "$GITHUB_REPOSITORY" \
      --json body,comments \
      --jq '.body, .comments[].body' \
      | grep -qF "$marker"; then
    echo "already reported by this run"
  else
    gh issue comment "$existing" \
      --repo "$GITHUB_REPOSITORY" --body-file issue-body.md
  fi
else
  gh issue create --repo "$GITHUB_REPOSITORY" \
    --label perf-change-point \
    --title "Sustained benchmark shift suspected" \
    --body-file issue-body.md
fi
