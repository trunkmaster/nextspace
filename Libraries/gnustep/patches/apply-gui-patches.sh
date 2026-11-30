#!/bin/sh
# Apply the pinned GUI series once and reject a stale cached patch set.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
target=$(CDPATH= cd -- "$1" && pwd)
wayland=${2:-0}
case "$wayland" in 0|1) ;; *) exit 1 ;; esac
cd "$target"
mkdir -p .nextspace-patches

scratch=$(mktemp -d "${TMPDIR:-/tmp}/nextspace-gui-patches.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
cat "$root/patches/gui-0_32_0-common.series" > "$scratch/series"
if [ "$wayland" = 1 ]; then
  cat "$root/patches/gui-0_32_0-wayland.series" >> "$scratch/series"
fi

: > "$scratch/applied"
: > "$scratch/paths"
while IFS= read -r source; do
  [ -n "$source" ] || continue
  patch_file="$root/$source"
  marker=".nextspace-patches/$(basename "$source").sha256"
  [ -f "$marker" ] || continue
  if [ "$(cat "$marker")" != "$(sha256sum "$patch_file" | cut -d ' ' -f 1)" ]; then
    echo "GUI patch set changed; use a fresh GUI source tree instead of $target" >&2
    exit 1
  fi
  printf '%s\n' "$source" >> "$scratch/applied"
  awk '/^(---|\+\+\+) [ab]\// { print substr($2, 3) }' "$patch_file" >> "$scratch/paths"
done < "$scratch/series"

if [ -s "$scratch/applied" ]; then
  # Later patches can change earlier hunks. Verify the cached series by
  # undoing the patches in reverse application order on copies of the files.
  mkdir "$scratch/source"
  sort -u "$scratch/paths" > "$scratch/files"
  while IFS= read -r path; do
    if [ -f "$path" ]; then
      mkdir -p "$scratch/source/$(dirname "$path")"
      cp -p "$path" "$scratch/source/$path"
    fi
  done < "$scratch/files"
  awk '{ source[NR] = $0 } END { for (i = NR; i > 0; i--) print source[i] }' \
    "$scratch/applied" > "$scratch/reverse"
  while IFS= read -r source; do
    if ! patch --directory "$scratch/source" --batch --force --reverse -p1 < "$root/$source" >/dev/null 2>&1; then
      echo "GUI patch marker does not match the source: $source; use a fresh GUI source tree" >&2
      exit 1
    fi
  done < "$scratch/reverse"
fi

while IFS= read -r source; do
  [ -n "$source" ] || continue
  patch_file="$root/$source"
  marker=".nextspace-patches/$(basename "$source").sha256"
  [ ! -f "$marker" ] || continue
  # Adopt an already applied, identical patch without reversing local sources.
  if ! patch --batch --force --reverse --dry-run -p1 < "$patch_file" >/dev/null 2>&1; then
    if ! patch --batch --forward --dry-run -p1 < "$patch_file" >/dev/null 2>&1; then
      echo "GUI patch does not match $target: $source; use a fresh GUI source tree" >&2
      exit 1
    fi
    patch --batch --forward -p1 < "$patch_file"
  fi
  sha256sum "$patch_file" | cut -d ' ' -f 1 > "$marker"
done < "$scratch/series"
