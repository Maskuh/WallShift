<div align="center">

<img src="assets/wallshift-logo.png" alt="WallShift logo" width="112" height="112" />

# WallShift

**Fast, lightweight per-monitor wallpaper switching for Windows & Linux.**

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=flat-square&logo=windows)
![Linux](https://img.shields.io/badge/Linux-Ubuntu%20%7C%20GNOME%20%7C%20KDE%20%7C%20Sway%20%7C%20Hyprland-FCC624?style=flat-square&logo=linux&logoColor=black)
![Version](https://img.shields.io/badge/version-2.4.2-6366F1?style=flat-square)
![License](https://img.shields.io/badge/license-All%20Rights%20Reserved-F97316?style=flat-square)

</div>

---

## Features

- **Per-monitor & resolution rules** — Assign different wallpapers per screen or resolution, with unique IDs even for virtual (`spacedesk` / remote) or duplicate monitors.
- **Animated wallpapers** — Looping muted videos (`.mp4`, `.mov`, `.wmv`, `.m4v`) and `.gif`s with fullscreen auto-pause and a dark placeholder backdrop when stopped.
- **Fit modes (global & per-monitor)** — Choose `Fill`, `Fit`, `Stretch`, `Center`, or `Span`, with optional per-rule fit overrides.
- **Profiles, drag-and-drop & backups** — Save/switch multi-monitor **Profiles** from the tray, drag files directly onto Settings boxes, and export/import portable `.json` configs.
- **Trusted Wi-Fi Network tab & live watch** — Dedicated **Network** tab listing connected, nearby, and saved Wi-Fi networks (double-click to trust), auto-recovery from `Identifying...`, and live network/power reaction.
- **Battery pause, hotkeys & custom lock screen** — Pause video wallpapers when unplugged, toggle Fallback/Icons/Identify via `Ctrl+Alt+F/H/I`, pick a custom Windows lock screen image (or leave blank for Fallback), and check for updates in-app.
- **Dark Settings UI & tray icon** — Custom-painted dark UI with live status line, thumbnails, `Identify Monitors` screen overlays, `Hide desktop icons`, and one-click `Photos/` switching.
- **Optional Wi-Fi fallback** — Automatically swaps to a safe fallback image on public or open networks (physical adapters only).
- **Tiny footprint** — Pure native C++17 on Windows (`~2–4 MB` commit, `~50 ms` startup, zero PowerShell); lightweight Python 3 + `.deb` on Linux. Same `wallshift-config.json` schema on both.

---

## Install

Grab the latest installers from [Releases](https://github.com/Maskuh/WallShift/releases) *(optional checksums in `SHA256SUMS.txt`)*:

**Windows 10 & 11**
- Run **`WallShift-Setup-2.4.2.exe`**, then double-click the tray icon (or right-click → **Settings...**).

**Ubuntu / Debian**
```bash
sudo apt install ./wallshift_2.4.2_all.deb
systemctl --user enable --now wallshift.service
# Optional (video wallpapers on GNOME Shell 46-50 Wayland):
gnome-extensions enable wallshift-video@wallshift
```
See [linux/README.md](linux/README.md) for source install and CLI flags.

---

## Quick Tips

- Drop images or videos into your `Photos/` folder and they show up automatically under **Main monitor wallpaper**.
- Use **Identify Monitors** (in Settings or `Monitors ▸`) to flash each display's ID and resolution.
- Uninstalling keeps your config and `Photos/` by default (optional checkbox on Windows, `--purge` on Linux `uninstall.sh`).

---

## Build from Source

```powershell
# Windows (MSVC 2022 + Inno Setup 6)
.\build.ps1 -Version 2.4.2
```

```bash
# Linux (Debian / Ubuntu)
./linux/build_deb.sh 2.4.2
```

---

## License

**All Rights Reserved.** Copyright © 2026 Maskuh. See [LICENSE](LICENSE).
