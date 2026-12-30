#!/usr/bin/env bash
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SRC_DIR}/.." && pwd)"
INSTALL_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/wallshift"
BIN_DIR="${HOME}/.local/bin"
SYSTEMD_DIR="${HOME}/.config/systemd/user"

echo "Installing WallShift Linux to ${INSTALL_DIR}..."
mkdir -p "${INSTALL_DIR}/Photos" "${INSTALL_DIR}/assets" "${BIN_DIR}" "${SYSTEMD_DIR}"

install -m 755 "${SRC_DIR}/wallshift.py" "${INSTALL_DIR}/wallshift.py"
if [[ -f "${REPO_ROOT}/assets/animated-placeholder.png" ]]; then
    install -m 644 "${REPO_ROOT}/assets/animated-placeholder.png" "${INSTALL_DIR}/assets/animated-placeholder.png"
fi

# Never overwrite an existing user config
if [[ ! -f "${INSTALL_DIR}/wallshift-config.json" ]]; then
    if [[ -f "${REPO_ROOT}/wallshift-config.example.json" ]]; then
        cp "${REPO_ROOT}/wallshift-config.example.json" "${INSTALL_DIR}/wallshift-config.json"
        # Reset Windows fallback path to auto-detect on Linux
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
    systemctl --user enable --now wallshift.service || true
fi

echo ""
echo "Done! Useful commands:"
echo "  wallshift --list-monitors"
echo "  wallshift --status"
echo "  wallshift --apply-once --force"
echo "  wallshift --toggle-fallback"
echo "  systemctl --user status wallshift.service"
echo "Config: ${INSTALL_DIR}/wallshift-config.json"
echo "Photos: ${INSTALL_DIR}/Photos/"
