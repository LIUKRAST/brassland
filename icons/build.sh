#!/usr/bin/env bash
set -euo pipefail
shopt -s nullglob
cd "$(dirname "$0")"

NAME="Brasscons"
OUT="${1:-../.local/share/icons/$NAME}"
SIZES=(16 32 48 64 128)

context_name() {
  case "$1" in
    apps) echo Applications ;;
    actions) echo Actions ;;
    places) echo Places ;;
    mimetypes) echo MimeTypes ;;
    devices) echo Devices ;;
    status) echo Status ;;
    categories) echo Categories ;;
    emblems) echo Emblems ;;
    *) echo Applications ;;
  esac
}

if [[ -L "$OUT" ]]; then echo "$OUT is a symlink, aborting"; exit 1; fi
rm -rf "$OUT"; mkdir -p "$OUT"

dirs=()
for ctx in */; do
  c=${ctx%/}
  files=("$ctx"*.png)
  (( ${#files[@]} )) || continue
  for s in "${SIZES[@]}"; do
    mkdir -p "$OUT/${s}x${s}/$c"
    for f in "${files[@]}"; do
      magick "$f" -filter point -resize "${s}x${s}" "$OUT/${s}x${s}/$c/$(basename "$f")"
    done
    dirs+=("${s}x${s}/$c")
  done
done

{
  echo "[Icon Theme]"
  echo "Name=$NAME"
  echo "Comment=Brassworks App Icons"
  echo "Inherits=Adwaita,hicolor"
  echo "Directories=$(IFS=,; echo "${dirs[*]}")"
  for d in "${dirs[@]}"; do
    s=${d%%x*}; c=${d#*/}
    printf '\n[%s]\nSize=%s\nContext=%s\nType=Fixed\n' "$d" "$s" "$(context_name "$c")"
  done
} > "$OUT/index.theme"

gtk-update-icon-cache -f -t "$OUT" >/dev/null 2>&1 || true
echo "Built ${#dirs[@]} directories in $OUT"
