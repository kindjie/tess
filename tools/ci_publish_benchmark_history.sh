#!/usr/bin/env bash
# Publishes this main run's benchmark baselines to the long-retention data
# branch, rebuilding on the new tip when a concurrent publication wins the
# push. Needs DATA_BRANCH, HEAD_SHA, RUN_ID and GITHUB_TOKEN.
#
# Run by the publish-benchmark-history job in .github/workflows/ci.yml (step
# "Publish to the data branch") from the repository root, with that step's
# environment.

set -euo pipefail
git config user.name "github-actions[bot]"
git config user.email \
  "41898282+github-actions[bot]@users.noreply.github.com"

# Every remote command carries the token, reads included, so a
# private repository reads as it writes. The header reaches each
# remote git process through its environment only, so neither
# .git/config nor the publication tool sees it.
auth="AUTHORIZATION: basic $(printf 'x-access-token:%s' \
  "$GITHUB_TOKEN" | base64 | tr -d '\n')"
unset GITHUB_TOKEN
authorized_git() {
  GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=http.extraheader \
    GIT_CONFIG_VALUE_0="$auth" git "$@"
}
data() { git -C ../data-branch "$@"; }
git worktree add --detach ../data-branch

# Build this run's publication on the branch's current tip (an
# orphan on the very first run). Every publication rewrites the
# top of index.json, so a rejected push cannot be rebased; the
# retry rebuilds the publication on the new tip instead.
publish_on_tip() {
  unchanged=false
  # Exit 2 means no such ref; anything else but 0 is a failure.
  found=0
  authorized_git ls-remote --exit-code --heads origin \
    "$DATA_BRANCH" >/dev/null || found=$?
  if [ "$found" != 0 ] && [ "$found" != 2 ]; then
    echo "error: could not query $DATA_BRANCH (exit $found)" >&2
    exit 1
  elif [ "$found" = 0 ]; then
    authorized_git -C ../data-branch fetch --no-tags --depth=1 \
      origin "$DATA_BRANCH"
    data checkout --quiet --force -B "$DATA_BRANCH" FETCH_HEAD
    data clean -fdxq
  elif [ "$1" = 1 ]; then
    data checkout --quiet --orphan "$DATA_BRANCH"
    data rm -rf --quiet . || true
  else
    echo "error: $DATA_BRANCH is absent after a rejected push" >&2
    exit 1
  fi
  python3 tools/publish_benchmark_data.py \
    --out-dir ../data-branch \
    --commit "$HEAD_SHA" \
    --timestamp "$(date -u +%Y-%m-%dT%H:%M:%SZ)" \
    --run-id "$RUN_ID" \
    baselines/*.json
  data add -A
  # Nothing staged means the tool wrote nothing new: benign on a
  # re-run of an unchanged commit, or when a concurrent run
  # already published it.
  if data diff --cached --quiet; then
    unchanged=true
    return 0
  fi
  data commit --quiet -m "Publish baselines for ${HEAD_SHA:0:12}"
}

for attempt in 1 2 3; do
  publish_on_tip "$attempt"
  if [ "$unchanged" = true ]; then
    echo "no change to publish"
    exit 0
  fi
  if authorized_git -C ../data-branch push origin "$DATA_BRANCH"; then
    exit 0
  fi
  echo "push rejected (attempt $attempt); rebuilding on the new tip"
done
echo "error: could not publish after 3 attempts" >&2
exit 1
