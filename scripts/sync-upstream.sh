#!/usr/bin/env bash
# Sync and rebase the decoupled Lumen extension stack onto an upstream tag or upstream/master.
# Usage:
#   ./scripts/sync-upstream.sh                       # rebase onto latest upstream release tag (including prereleases)
#   ./scripts/sync-upstream.sh v2026.1223.62735.杂鱼 # rebase onto a specific upstream tag
#   ./scripts/sync-upstream.sh master                # rebase onto upstream/master
set -euo pipefail

UPSTREAM_REMOTE="${UPSTREAM_REMOTE:-upstream}"
UPSTREAM_REPO="AlkaidLab/foundation-sunshine"
TARGET_ARG="${1:-}"

if ! git remote get-url "$UPSTREAM_REMOTE" >/dev/null 2>&1; then
  git remote add "$UPSTREAM_REMOTE" "https://github.com/${UPSTREAM_REPO}.git"
fi

git config rerere.enabled true
git fetch --tags "$UPSTREAM_REMOTE" master

if [[ -z "$TARGET_ARG" ]]; then
  TARGET_REF="$(gh api "repos/${UPSTREAM_REPO}/releases?per_page=20" --jq '[.[] | select(.draft == false and any(.assets[]?; .name | test("Portable-x64\\.zip$")))] | .[0].tag_name')"
  echo "Resolved latest upstream release tag: ${TARGET_REF}"
elif [[ "$TARGET_ARG" == "master" ]]; then
  TARGET_REF="${UPSTREAM_REMOTE}/master"
else
  TARGET_REF="$TARGET_ARG"
fi

TARGET_SHA="$(git rev-parse "${TARGET_REF}^{commit}")"
CURRENT_BASE="$(git merge-base HEAD "${UPSTREAM_REMOTE}/master")"
COUNT="$(git rev-list --count "${CURRENT_BASE}..HEAD")"

echo "Rebasing ${COUNT} Lumen commits from ${CURRENT_BASE:0:8} onto ${TARGET_REF} (${TARGET_SHA:0:8})..."
git rebase --onto "$TARGET_SHA" "$CURRENT_BASE" HEAD

echo "Rebase succeeded! Running web unit tests..."
node --test tests/web/*.mjs
echo "Done. Push with: git push --force-with-lease origin HEAD:lumen-main"
