#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN_PATH="$SCRIPT_DIR/build/bin/pc-configurator"
ICON_SRC="$SCRIPT_DIR/build/appicon.png"

mkdir -p "$HOME/.local/bin" \
         "$HOME/.local/share/applications" \
         "$HOME/.local/share/icons/hicolor/256x256/apps"

cp "$ICON_SRC" "$HOME/.local/share/icons/hicolor/256x256/apps/ka9-mouse-config.png"
ln -sf "$BIN_PATH" "$HOME/.local/bin/ka9-mouse-config"

cat > "$HOME/.local/share/applications/ka9-mouse-config.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=KA9 Mouse Settings
GenericName=Mouse Configurator
Comment=Configure KA9 BLE Mouse sensitivity, axes, CPI, and scroll wheel over Bluetooth
Exec=$BIN_PATH
Icon=ka9-mouse-config
Terminal=false
Categories=Settings;HardwareSettings;Utility;
Keywords=mouse;bluetooth;ka9;cpi;scroll;settings;
StartupNotify=true
EOF

command -v update-desktop-database >/dev/null && update-desktop-database "$HOME/.local/share/applications" || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" || true

echo "Installed launcher: $HOME/.local/share/applications/ka9-mouse-config.desktop"
echo "Installed CLI symlink: $HOME/.local/bin/ka9-mouse-config"
