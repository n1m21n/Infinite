#!/usr/bin/env bash
# Temporary (crumble-render.yml): copy <dir> into <dest> on the branch and push, retrying over parallel jobs.
set -euo pipefail
src=$1 dest=$2 msg=$3
[ -d "$src" ] && [ -n "$(ls -A "$src")" ] || exit 0
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
keep=$(mktemp -d)
cp -r "$src"/. "$keep"
for attempt in 1 2 3 4 5 6; do
  git fetch --depth=1 origin "$GITHUB_REF_NAME"
  git checkout -q --force FETCH_HEAD
  mkdir -p "$dest"
  cp -r "$keep"/. "$dest"
  git add "$dest"
  git diff --cached --quiet && exit 0
  git commit -qm "$msg"
  git push origin "HEAD:$GITHUB_REF_NAME" && exit 0
  sleep $((attempt * 5))
done
exit 1
