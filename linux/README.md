# WallShift for Linux

Lightweight, event-driven per-monitor wallpaper switching for **GNOME (Wayland/X11)**, **KDE Plasma**, **Sway**, **Hyprland**, and **X11**, sharing the exact same `wallshift-config.json` schema as WallShift for Windows.

## Quick Start

```bash
cd WallShift/linux
chmod +x install.sh uninstall.sh wallshift.py
./install.sh
```

Installs per-user into `~/.local/share/wallshift/` (no `sudo` required), adds `~/.local/bin/wallshift`, and enables `wallshift.service` (`systemd --user`).

## Commands

```bash
wallshift --list-monitors       # Show detected monitors, ShortIds, and scaling
wallshift --status              # Print resolved wallpaper assignments & network state
wallshift --apply-once --force  # Apply rules once immediately
wallshift --toggle-fallback     # Toggle manual fallback override
wallshift --toggle-pause        # Pause / resume automatic switching
systemctl --user status wallshift.service
```

## Features

- **Zero heavy runtime** — Pure Python 3 + system `PyGObject` (`GLib`/`Gio`) + `Pillow`.
- **Event-driven (zero polling)** — Listens directly to `org.gnome.Mutter.DisplayConfig` (`MonitorsChanged`), `NetworkManager` (`StateChanged`), and config file edits (`Gio.FileMonitor`).
- **Multi-monitor GNOME Wayland** — Automatically stitches a composite PNG scaled to each monitor's physical resolution (`picture-options = spanned`) so per-monitor wallpapers work seamlessly on GNOME.
- **Public Wi-Fi fallback** — Uses `nmcli` to detect open/unsecured Wi-Fi or offline state and swap cleanly to `FallbackWallpaper`.
- **Optional animated wallpapers** — Uses `mpvpaper` if installed (falling back cleanly to WallShift's dark `animated-placeholder.png` backdrop otherwise).

## Uninstall

```bash
./uninstall.sh          # Keeps wallshift-config.json and Photos/
./uninstall.sh --purge  # Removes all user data too
```
