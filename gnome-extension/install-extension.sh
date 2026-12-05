#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
UUID="ka9-mouse@fred.local"
EXT_SRC="$SCRIPT_DIR/$UUID"
EXT_DST="$HOME/.local/share/gnome-shell/extensions/$UUID"

mkdir -p "$HOME/.local/share/gnome-shell/extensions"
rm -rf "$EXT_DST"
cp -r "$EXT_SRC" "$EXT_DST"

if command -v gnome-extensions >/dev/null 2>&1; then
  gnome-extensions enable "$UUID" || true
fi

echo "Installed GNOME Quick Settings extension to: $EXT_DST"
