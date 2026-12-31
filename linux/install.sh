#!/usr/bin/env bash
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SRC_DIR}/.." && pwd)"
INSTALL_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/wallshift"
BIN_DIR="${HOME}/.local/bin"
APPS_DIR="${HOME}/.local/share/applications"
ICONS_DIR="${HOME}/.local/share/icons/hicolor/256x256/apps"
EXT_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/gnome-shell/extensions/wallshift-video@wallshift"
SYSTEMD_DIR="${HOME}/.config/systemd/user"

echo "Installing WallShift Linux to ${INSTALL_DIR}..."
mkdir -p "${INSTALL_DIR}/Photos" "${INSTALL_DIR}/assets" "${BIN_DIR}" "${APPS_DIR}" "${ICONS_DIR}" "${EXT_DIR}" "${SYSTEMD_DIR}"

install -m 755 "${SRC_DIR}/wallshift.py" "${INSTALL_DIR}/wallshift.py"
install -m 755 "${SRC_DIR}/video_player.py" "${INSTALL_DIR}/video_player.py"
install -m 644 "${SRC_DIR}/settings_ui.py" "${INSTALL_DIR}/settings_ui.py"
install -m 644 "${SRC_DIR}/tray.py" "${INSTALL_DIR}/tray.py"

if [[ -d "${SRC_DIR}/gnome-extension/wallshift-video@wallshift" ]]; then
    install -m 644 "${SRC_DIR}/gnome-extension/wallshift-video@wallshift/metadata.json" "${EXT_DIR}/metadata.json"
    install -m 644 "${SRC_DIR}/gnome-extension/wallshift-video@wallshift/extension.js" "${EXT_DIR}/extension.js"
fi

for asset in animated-placeholder.png wallshift-logo.png; do
    if [[ -f "${REPO_ROOT}/assets/${asset}" ]]; then
        install -m 644 "${REPO_ROOT}/assets/${asset}" "${INSTALL_DIR}/assets/${asset}"
    fi
done

# Never overwrite an existing user config
if [[ ! -f "${INSTALL_DIR}/wallshift-config.json" ]]; then
    if [[ -f "${REPO_ROOT}/wallshift-config.example.json" ]]; then
        cp "${REPO_ROOT}/wallshift-config.example.json" "${INSTALL_DIR}/wallshift-config.json"
        python3 - <<PY
import json, pathlib
p = pathlib.Path("${INSTALL_DIR}/wallshift-config.json")
data = json.loads(p.read_text(encoding="utf-8"))
data.setdefault("Wallpaper", {})["FallbackWallpaper"] = ""
p.write_text(json.dumps(data, indent=4) + "\n", encoding="utf-8")
PY
    fi
fi

# CLI wrapper
cat > "${BIN_DIR}/wallshift" <<EOF
#!/usr/bin/env bash
exec python3 "${INSTALL_DIR}/wallshift.py" --config "${INSTALL_DIR}/wallshift-config.json" "\$@"
EOF
chmod +x "${BIN_DIR}/wallshift"

if [[ -f "${REPO_ROOT}/assets/wallshift-logo.png" ]]; then
    install -m 644 "${REPO_ROOT}/assets/wallshift-logo.png" "${ICONS_DIR}/wallshift-settings.png"
    command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "${HOME}/.local/share/icons/hicolor" >/dev/null 2>&1 || true
fi

# App launcher entry so "WallShift Settings" appears in Ubuntu Apps / Activities
cat > "${APPS_DIR}/wallshift-settings.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=WallShift Settings
Comment=Configure per-monitor wallpapers, presets, and fallback
Exec=${BIN_DIR}/wallshift --settings
Icon=wallshift-settings
StartupWMClass=wallshift-settings
Categories=Settings;DesktopSettings;
Terminal=false
EOF

# systemd user service (auto-start at graphical login)
cat > "${SYSTEMD_DIR}/wallshift.service" <<EOF
[Unit]
Description=WallShift Linux Wallpaper Watcher
After=graphical-session.target NetworkManager.service
PartOf=graphical-session.target

[Service]
Type=simple
ExecStart=/usr/bin/python3 ${INSTALL_DIR}/wallshift.py --config ${INSTALL_DIR}/wallshift-config.json
Restart=on-failure
RestartSec=3

[Install]
WantedBy=graphical-session.target
EOF

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user daemon-reload
    systemctl --user enable wallshift.service || true
    systemctl --user restart wallshift.service || true
fi

if ! python3 -c "import gi; gi.require_version('AyatanaAppIndicator3', '0.1')" 2>/dev/null && \
   ! python3 -c "import gi; gi.require_version('AppIndicator3', '0.1')" 2>/dev/null; then
    echo ""
    echo "NOTE: For the top-bar tray icon on Ubuntu/GNOME, run:"
    echo "  sudo apt install -y gir1.2-ayatanaappindicator3-0.1 gir1.2-gtk-3.0"
    echo "  systemctl --user restart wallshift.service"
fi

echo ""
echo "Done! Useful commands:"
echo "  wallshift --settings          # Open dark GTK Settings UI"
echo "  wallshift --list-monitors     # Show detected monitors"
echo "  wallshift --status            # Show resolved status JSON"
echo "  wallshift --apply-once --force"
echo "  systemctl --user status wallshift.service"
echo "Config: ${INSTALL_DIR}/wallshift-config.json"
echo "Photos: ${INSTALL_DIR}/Photos/"
