#!/usr/bin/env bash
set -euo pipefail

INSTALL_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/wallshift"
BIN_FILE="${HOME}/.local/bin/wallshift"
SERVICE_FILE="${HOME}/.config/systemd/user/wallshift.service"
PURGE=0

if [[ "${1:-}" == "--purge" ]]; then
    PURGE=1
fi

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user disable --now wallshift.service 2>/dev/null || true
fi

rm -f "${SERVICE_FILE}" "${BIN_FILE}" "${HOME}/.local/share/applications/wallshift-settings.desktop" "${HOME}/.local/share/icons/hicolor/256x256/apps/wallshift-settings.png"
rm -f "${INSTALL_DIR}/wallshift.py" "${INSTALL_DIR}/video_player.py" "${INSTALL_DIR}/settings_ui.py" "${INSTALL_DIR}/tray.py"
rm -rf "${INSTALL_DIR}/assets" "${HOME}/.cache/wallshift" "${XDG_DATA_HOME:-$HOME/.local/share}/gnome-shell/extensions/wallshift-video@wallshift"

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user daemon-reload 2>/dev/null || true
fi

if [[ "${PURGE}" -eq 1 ]]; then
    rm -rf "${INSTALL_DIR}" "${XDG_STATE_HOME:-$HOME/.local/state}/wallshift"
    echo "WallShift Linux and all user data removed."
else
    echo "WallShift Linux removed. Config and Photos/ preserved at ${INSTALL_DIR}."
    echo "Pass --purge to delete user data too."
fi
