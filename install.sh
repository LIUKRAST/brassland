#!/usr/bin/env bash
# Brassland installer: checks dependencies, renders the configs from
# brassland.toml and links them into ~ with GNU stow.
#
#   ./install.sh            install
#   ./install.sh --force    install even if some dependencies are missing
#   ./install.sh --uninstall
set -euo pipefail

here="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
pkg="$(basename "$here")"
parent="$(dirname "$here")"
force=0

bold() { printf '\033[1m%s\033[0m\n' "$*"; }
warn() { printf '\033[33m%s\033[0m\n' "$*"; }
err()  { printf '\033[31m%s\033[0m\n' "$*" >&2; }

case "${1:-}" in
    --force) force=1 ;;
    --uninstall)
        stow -D --no-folding -d "$parent" -t "$HOME" "$pkg"
        bold "Brassland unlinked from $HOME."
        exit 0 ;;
    "") ;;
    *) err "Unknown option: $1"; exit 1 ;;
esac

# 1. Dependencies -----------------------------------------------------------
bold "Checking dependencies..."
missing=(); optional=()
while read -r name cmd kind _; do
    [[ -z "${name:-}" || "$name" == \#* ]] && continue
    command -v "$cmd" >/dev/null 2>&1 && continue
    if [[ "$kind" == required ]]; then missing+=("$name"); else optional+=("$name"); fi
done < "$here/packages.txt"

if ((${#optional[@]})); then
    warn "Optional, not installed: ${optional[*]}"
fi
if ((${#missing[@]})); then
    err "Missing: ${missing[*]}"
    echo "On Arch:  sudo pacman -S --needed ${missing[*]}"
    ((force)) || { echo "Install them (or rerun with --force)."; exit 1; }
fi

python3 -c 'import sys; sys.exit(sys.version_info < (3, 11))' \
    || { err "Python >= 3.11 is required (tomllib)."; exit 1; }

# 2. Render the configs -----------------------------------------------------
bold "Rendering configs from brassland.toml..."
"$here/render.py"

# 3. Back up files that would block stow, then link ---------------------------
dry_run=$(stow -n --no-folding -d "$parent" -t "$HOME" "$pkg" 2>&1 || true)
conflicts=$(sed -n -e 's/.*over existing target \(.*\) since.*/\1/p' \
                   -e 's/.*existing target is [^:]*: \(.*\)/\1/p' <<< "$dry_run")
if [[ -n "$conflicts" ]]; then
    backup="$HOME/.brassland-backup/$(date +%Y%m%d-%H%M%S)"
    warn "Moving existing files to $backup:"
    while IFS= read -r f; do
        [[ -z "$f" ]] && continue
        echo "  ~/$f"
        mkdir -p "$backup/$(dirname "$f")"
        mv "$HOME/$f" "$backup/$f"
    done <<< "$conflicts"
fi

bold "Linking into $HOME..."
stow -R --no-folding -d "$parent" -t "$HOME" "$pkg"
fc-cache -f >/dev/null 2>&1 || true

# 4. Next steps ---------------------------------------------------------------
echo
bold "Done. Remaining steps:"

hyprland_lua="${XDG_CONFIG_HOME:-$HOME/.config}/hypr/hyprland.lua"
if ! grep -qs 'require("init")' "$hyprland_lua"; then
    echo "  - Add this line at the top of $hyprland_lua:"
    echo '        require("init")'
fi

if ! hyprpm list 2>/dev/null | grep -q brasswindows; then
    echo "  - Install the brass-windows plugin:"
    echo "        hyprpm update"
    echo "        hyprpm add https://github.com/LiukRast/brass-windows"
    echo "        hyprpm enable brasswindows"
fi

echo "  - Reload: hyprctl reload, restart waybar and kitty."
echo "  - Tweak colors and scale in $here/brassland.toml, then run ./render.py again."
