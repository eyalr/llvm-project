#!/usr/bin/env bash
set -euo pipefail
if (( $# != 1 )); then
  echo "Usage: fetch-sources.sh RELEASE_FILES_DIR" >&2
  exit 2
fi
manifest="$(cd "$(dirname "$0")" && pwd)/sources.sha256"
mkdir -p "$1"
cd "$1"
while read -r hash path; do
  mkdir -p "$(dirname "$path")"
  if ! printf '%s  %s\n' "$hash" "$path" | sha256sum -c --quiet 2>/dev/null; then
    curl -fLsS --retry 2 "https://raw.githubusercontent.com/git/git/$path" -o "$path"
  fi
done <"$manifest"
sha256sum -c "$manifest"
