#!/usr/bin/env bash
set -euo pipefail
umask 022

VERSION="${1:-2.0.0}"
SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SRC_DIR}/.." && pwd)"
DIST_DIR="${REPO_ROOT}/dist"
STAGE="$(mktemp -d)"
trap 'rm -rf "${STAGE}"' EXIT

if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "ERROR: dpkg-deb not found. Run this on Debian/Ubuntu (or in GitHub Actions ubuntu-latest)." >&2
    exit 1
fi

PKG_ROOT="${STAGE}/wallshift_${VERSION}_all"
mkdir -p \
    "${PKG_ROOT}/DEBIAN" \
    "${PKG_ROOT}/usr/lib/wallshift" \
    "${PKG_ROOT}/usr/bin" \
    "${PKG_ROOT}/usr/share/wallshift/assets" \
    "${PKG_ROOT}/usr/share/gnome-shell/extensions/wallshift-video@wallshift" \
    "${PKG_ROOT}/usr/share/applications" \
    "${PKG_ROOT}/usr/share/icons/hicolor/256x256/apps" \
    "${PKG_ROOT}/usr/lib/systemd/user"

# Application modules
install -m 755 "${SRC_DIR}/wallshift.py" "${PKG_ROOT}/usr/lib/wallshift/wallshift.py"
install -m 755 "${SRC_DIR}/video_player.py" "${PKG_ROOT}/usr/lib/wallshift/video_player.py"
install -m 644 "${SRC_DIR}/settings_ui.py" "${PKG_ROOT}/usr/lib/wallshift/settings_ui.py"
install -m 644 "${SRC_DIR}/tray.py" "${PKG_ROOT}/usr/lib/wallshift/tray.py"

# Companion GNOME Shell 46-50 extension for native video wallpapers on GNOME Wayland
install -m 644 "${SRC_DIR}/gnome-extension/wallshift-video@wallshift/metadata.json" "${PKG_ROOT}/usr/share/gnome-shell/extensions/wallshift-video@wallshift/metadata.json"
install -m 644 "${SRC_DIR}/gnome-extension/wallshift-video@wallshift/extension.js" "${PKG_ROOT}/usr/share/gnome-shell/extensions/wallshift-video@wallshift/extension.js"

# Assets & starter config
install -m 644 "${REPO_ROOT}/assets/animated-placeholder.png" "${PKG_ROOT}/usr/share/wallshift/assets/animated-placeholder.png"
install -m 644 "${REPO_ROOT}/assets/wallshift-logo.png" "${PKG_ROOT}/usr/share/wallshift/assets/wallshift-logo.png"
install -m 644 "${REPO_ROOT}/assets/wallshift-logo.png" "${PKG_ROOT}/usr/share/icons/hicolor/256x256/apps/wallshift-settings.png"
install -m 644 "${REPO_ROOT}/wallshift-config.example.json" "${PKG_ROOT}/usr/share/wallshift/wallshift-config.example.json"

# CLI launcher
cat > "${PKG_ROOT}/usr/bin/wallshift" <<'EOF'
#!/usr/bin/env bash
exec /usr/bin/python3 /usr/lib/wallshift/wallshift.py "$@"
EOF
chmod 755 "${PKG_ROOT}/usr/bin/wallshift"

# Desktop entry (matches GLib.set_prgname("wallshift-settings") for crisp dock icon)
cat > "${PKG_ROOT}/usr/share/applications/wallshift-settings.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=WallShift Settings
Comment=Configure per-monitor wallpapers, presets, and fallback
Exec=/usr/bin/wallshift --settings
Icon=wallshift-settings
StartupWMClass=wallshift-settings
Categories=Settings;DesktopSettings;
Terminal=false
EOF

# systemd user service
cat > "${PKG_ROOT}/usr/lib/systemd/user/wallshift.service" <<'EOF'
[Unit]
Description=WallShift Linux Wallpaper Watcher
After=graphical-session.target NetworkManager.service
PartOf=graphical-session.target

[Service]
Type=simple
ExecStart=/usr/bin/python3 /usr/lib/wallshift/wallshift.py
Restart=on-failure
RestartSec=3

[Install]
WantedBy=graphical-session.target
EOF

# DEBIAN/control
cat > "${PKG_ROOT}/DEBIAN/control" <<EOF
Package: wallshift
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: all
Maintainer: Maskuh <noreply@github.com>
Depends: python3 (>= 3.10), python3-gi, python3-pil, gir1.2-gtk-3.0, network-manager
Recommends: gir1.2-ayatanaappindicator3-0.1, gir1.2-gtk-4.0, gir1.2-gstreamer-1.0, gstreamer1.0-gtk4, gstreamer1.0-libav, gstreamer1.0-plugins-bad, swaybg
Suggests: mpvpaper
Description: Lightweight event-driven per-monitor wallpaper switcher
 WallShift manages per-monitor wallpapers, resolution rules, quick presets,
 optional untrusted-network fallback, and optional animated wallpapers across
 GNOME Wayland, KDE Plasma, Sway, Hyprland, and X11.
EOF

# DEBIAN/postinst
cat > "${PKG_ROOT}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
echo ""
echo "WallShift installed!"
echo "  Start service:          systemctl --user enable --now wallshift.service"
echo "  GNOME video extension:  gnome-extensions enable wallshift-video@wallshift  (optional, Wayland)"
echo "  Open Settings:          wallshift --settings"
echo ""
exit 0
EOF
chmod 755 "${PKG_ROOT}/DEBIAN/postinst"

# DEBIAN/postrm
cat > "${PKG_ROOT}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 755 "${PKG_ROOT}/DEBIAN/postrm"

mkdir -p "${DIST_DIR}"
OUT_DEB="${DIST_DIR}/wallshift_${VERSION}_all.deb"
dpkg-deb --build --root-owner-group "${PKG_ROOT}" "${OUT_DEB}"
echo "Built ${OUT_DEB}"
ls -lh "${OUT_DEB}"
