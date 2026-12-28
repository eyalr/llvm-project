#!/usr/bin/env bash
set -euo pipefail

if (( $# != 2 )); then
  echo "Usage: history.sh RELEASE_FILES_DIR EMPTY_REPO_DIR" >&2
  exit 2
fi
releases=$(realpath "$1")
repo=$(realpath -m "$2")
tags=(v2.44.0 v2.45.0 v2.46.0 v2.47.0 v2.48.0)
files=(blame.c diff.c merge-ort.c read-cache.c revision.c)

mkdir -p "$repo"
test -z "$(ls -A "$repo")"
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
export GIT_AUTHOR_NAME='Git release snapshot' GIT_COMMITTER_NAME='Git release snapshot'
export GIT_AUTHOR_EMAIL=release@example.invalid GIT_COMMITTER_EMAIL=release@example.invalid
git init --quiet --object-format=sha1 "$repo"
git -C "$repo" config core.autocrlf false
git -C "$repo" config commit.gpgsign false

for i in "${!tags[@]}"; do
  tag=${tags[i]}
  for path in "${files[@]}"; do
    cp "$releases/$tag/$path" "$repo/$path"
  done
  export GIT_AUTHOR_DATE="2025-01-0$((i + 1))T00:00:00Z"
  export GIT_COMMITTER_DATE="$GIT_AUTHOR_DATE"
  git -C "$repo" add -- "${files[@]}"
  git -C "$repo" commit --quiet -m "${tags[i]}"
done
git -C "$repo" tag releases

# A separate copy workload keeps its upstream source bytes but introduces
# a new path so blame's cross-file attribution has known candidates.
cat "$repo/blame.c" "$repo/diff.c" "$repo/revision.c" >"$repo/copied.c"
export GIT_AUTHOR_DATE=2025-01-06T00:00:00Z GIT_COMMITTER_DATE=2025-01-06T00:00:00Z
git -C "$repo" add copied.c
git -C "$repo" commit --quiet -m 'Copy blame, diff and revision code to a new path'
git -C "$repo" tag copied
