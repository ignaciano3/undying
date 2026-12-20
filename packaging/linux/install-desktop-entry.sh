#!/usr/bin/env sh
set -eu

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
ICON_DIR="${DATA_HOME}/icons/hicolor/256x256/apps"
APPS_DIR="${DATA_HOME}/applications"

ICON_SRC="${SCRIPT_DIR}/media/ui/app_icon.png"
if [ ! -f "${ICON_SRC}" ]; then
    echo "Error: icon not found at ${ICON_SRC}" >&2
    exit 1
fi

mkdir -p "${ICON_DIR}" "${APPS_DIR}"
install -m 644 "${ICON_SRC}" "${ICON_DIR}/com.undying.client.png"

cat > "${APPS_DIR}/com.undying.client.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Undying
Comment=2.5D Cooperative Zombie Survival Shooter
Exec="${SCRIPT_DIR}/undying_client"
Path=${SCRIPT_DIR}
Icon=com.undying.client
Categories=Game;ActionGame;
Terminal=false
StartupWMClass=com.undying.client
EOF

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "${APPS_DIR}" >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "${DATA_HOME}/icons/hicolor" >/dev/null 2>&1 || true
fi

echo "Installed Undying desktop entry and icon to ${DATA_HOME}."
