# WallShift for Linux

Lightweight, event-driven per-monitor wallpaper switching for **GNOME (Wayland/X11)**, **KDE Plasma**, **Sway**, **Hyprland**, and **X11**, sharing the exact same `wallshift-config.json` schema as WallShift for Windows.

## Install (`.deb` — recommended)

```bash
sudo apt install ./wallshift_2.0.0_all.deb
systemctl --user enable --now wallshift.service

# Optional: native video wallpapers on GNOME Shell 46-50 Wayland
gnome-extensions enable wallshift-video@wallshift
```

### Build `.deb` from Source

```bash
./linux/build_deb.sh 2.0.0
# Outputs dist/wallshift_2.0.0_all.deb
```

### Source Install (no `sudo`)

```bash
cd WallShift/linux
./install.sh
```

Installs per-user into `~/.local/share/wallshift/`, adds `~/.local/bin/wallshift`, creates the **WallShift Settings** app launcher entry (`StartupWMClass=wallshift-settings`), installs the GNOME Wayland video extension, and enables `wallshift.service` (`systemd --user`).

## Commands

```bash
wallshift --settings            # Open dark 3-tab GTK3 Settings UI
wallshift --list-monitors       # Show detected monitors, ShortIds, and scaling
wallshift --identify            # Flash monitor ID/resolution badges on each screen
wallshift --status              # Print resolved wallpaper assignments & network state
wallshift --apply-once --force  # Apply rules once immediately
wallshift --toggle-fallback     # Toggle manual fallback override
wallshift --toggle-pause        # Pause / resume automatic switching
wallshift --toggle-icons        # Toggle desktop icons (DING / Nemo / legacy)
systemctl --user status wallshift.service
```

## Features

- **Zero heavy runtime** — Pure Python 3 + system `PyGObject` (`GLib`/`Gio`/`GTK`) + `Pillow`.
- **Event-driven (zero polling)** — Listens to `org.gnome.Mutter.DisplayConfig` (`MonitorsChanged`), `NetworkManager` (`StateChanged`), `wallshift-config.json`, and `Photos/` directory changes (`Gio.FileMonitor`).
- **Multi-monitor GNOME Wayland** — Stitches a composite PNG scaled to each monitor's physical resolution (`picture-options = spanned`), with clean connector IDs (`Meta-0`, `Meta-1`, `Meta-2`) for virtual/remote and duplicate monitors.
- **Native GNOME Wayland video wallpapers** — Bundled `wallshift-video@wallshift` Shell 46–50 extension + GTK4/GStreamer `video_player.py` (falls back to `mpvpaper` on wlroots compositors, or WallShift's dark `animated-placeholder.png` backdrop). Fullscreen auto-pause uses `SIGSTOP`/`SIGCONT` on `mpvpaper`.
- **Public Wi-Fi fallback** — Uses `nmcli` to detect open/unsecured Wi-Fi or offline state and swap cleanly to `FallbackWallpaper`.
- **Top-bar tray icon & Settings UI** — `AyatanaAppIndicator3` indicator with click-to-copy `ShortId`, `Identify monitors`, `Hide desktop icons`, live `Photos/` menu refresh, and `Check for updates...` link.

## Uninstall

```bash
# .deb package (keeps ~/.local/share/wallshift/ config & Photos/):
sudo apt remove wallshift

# Source install:
./uninstall.sh          # Keeps wallshift-config.json and Photos/
./uninstall.sh --purge  # Removes all user data too
```
