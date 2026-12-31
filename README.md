<div align="center">

<img src="assets/wallshift-logo.png" alt="WallShift logo" width="128" height="128" />

# WallShift

**Ultra-light, event-driven per-monitor wallpaper switching for Windows 10/11 & Linux.**

*Native C++17 on Windows. Python 3 + Mutter/Wayland/X11 on Linux. Zero polling. Zero bloat.*

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=flat-square&logo=windows)
![Linux](https://img.shields.io/badge/Linux-Ubuntu%20%7C%20GNOME%20%7C%20KDE%20%7C%20Sway%20%7C%20Hyprland-FCC624?style=flat-square&logo=linux&logoColor=black)
![Version](https://img.shields.io/badge/version-2.0.0-6366F1?style=flat-square)
![License](https://img.shields.io/badge/license-All%20Rights%20Reserved-F97316?style=flat-square)

</div>

---

## Table of Contents

- [Why WallShift?](#why-wallshift)
- [Features](#features)
- [Footprint Benchmarks](#footprint-benchmarks)
- [How It Works](#how-it-works)
- [Quick Start](#quick-start)
- [System Tray Menu](#system-tray-menu)
- [Configuration Reference](#configuration-reference)
- [Repository Layout](#repository-layout)
- [Building from Source](#building-from-source)
- [Uninstall & Data Safety](#uninstall--data-safety)
- [License](#license)

---

## Why WallShift?

Multi-monitor wallpaper management shouldn't take 150+ MB of RAM or scramble your screens every time you plug in a dock, TV, or virtual display:

- **Windows:** Pure native **C++17** (`WallShift.exe` `432 KB` + `WallShiftVideo.exe` `209 KB`) — **zero PowerShell, zero .NET, zero WPF, zero VC++ Redistributable**. Uses native `IDesktopWallpaper`, `INetworkListManager`, `Direct3D 11`, `IMFMediaEngine`, and `WIC` thumbnails.
- **Linux:** Tiny **Python 3 + PyGObject + Pillow** daemon packaged as a standard **`.deb`** — supports **GNOME Wayland (incl. native video extension for Shell 46–50)**, **KDE Plasma**, **Sway**, **Hyprland**, and **X11**.
- **Shared config:** Windows and Linux read the exact same `wallshift-config.json` schema.

---

## Features

- **Per-Monitor & Resolution Rules** — Assign distinct wallpapers to primary, secondary, exact monitor IDs (`ShortId` / connector name), or screen resolutions (`Width × Height`). Per-monitor rules take priority over generic resolution rules.
- **Unique Virtual & Duplicate Monitor IDs** — Automatically disambiguates multiple `spacedesk` / `Default_Monitor` displays (or identical physical monitors) using Windows `UID` (`Default_Monitor_UID256`, `UID259`), and GNOME remote/duplicate displays using clean connector IDs (`Meta-0`, `Meta-1`, `Meta-2`). Disconnected `NO_BOUNDS` virtual displays are skipped cleanly.
- **Ultra-Light Animated Wallpapers** — Muted, seamlessly looping videos (`.mp4`, `.mov`, `.wmv`, `.m4v`) on GPU via `WallShiftVideo.exe` on Windows, or GTK4 + GStreamer (`wallshift-video@wallshift` GNOME Shell 46–50 extension) / `mpvpaper` on Linux. Includes **fullscreen auto-pause** and a sleek dark WallShift backdrop (`assets/animated-placeholder.png`).
- **Instant Dark 3-Tab Settings UI** — Native Win32 dark dialog on Windows (fast scaled **WIC thumbnails** on Main, Secondary, and Fallback) and dark GTK3 UI on Linux (with dedicated dock icon).
- **`Identify Monitors` Overlay** — Flashes crisp dark number/ID/resolution badges on each connected display for 2.2 seconds right from Settings or the tray menu.
- **Event-Driven & Network-Aware** — Zero polling. Reacts to display hot-plug, sleep resume, config edits, and **physical-adapter-only** untrusted/open Wi-Fi checks (ignoring virtual VPN adapters like Tailscale, Docker, Hyper-V, WSL).
- **Tray Extras** — Click any monitor row to copy its `ShortId`, instant **Hide desktop icons** toggle, auto-scanned `Photos/` switcher, **Check for updates...** link (zero background polling).

---

## Footprint Benchmarks

Measured live on Windows 11 (`1600×900`, Intel Iris Xe):

| Workload | Old PowerShell / WPF | **WallShift v2.0.0 (Native C++)** |
|---|---:|---:|
| Idle watcher (3 monitors) | 20.7 MB WS / 113.4 MB commit | **`0.19 MB` WS / `2.24 MB` commit** |
| Watcher startup | 1,394–3,041 ms | **`63–125 ms`** |
| With dark Settings UI + 3 thumbnails open | ~113 MB+ / ~8–10 s open | **`4.18 MB` WS / `2.62 MB` commit / `414 ms` cold** |
| Animated video (`1600×900 @ 30fps` H.264) | ~150 MB | **`8–12 MB` Private WS / `1.2%` CPU** |
| Resident `powershell.exe` processes | 1 | **`0`** |

---

## How It Works

```mermaid
flowchart LR
    A["OS Event<br/>(Display / Hot-Plug /<br/>Resume / Config / Network)"] --> B["Debounce<br/>(default 150 ms)"]
    B --> C{"Paused?"}
    C -- Yes --> Z["No-op"]
    C -- No --> D["Resolve Rules<br/>Fallback -> ShortId -> Resolution -><br/>Preferred Primary / Secondary"]
    D --> E{"State Changed?"}
    E -- No --> Z
    E -- Yes --> F["Native Apply<br/>(IDesktopWallpaper / WallShiftVideo<br/>or Mutter / Sway / KDE / Hyprland)"]
    F --> G["Update Tray Status<br/>& Rotating Log"]
```

- **Priority order (highest wins):**
  1. Manual override (`ForceFallbackWallpaper`)
  2. Optional untrusted/open network fallback (`AutoFallbackOnUntrustedNetwork`, physical adapters only)
  3. Specific per-monitor rules (`TvMonitorRules` — `ShortId` / unique `UID` / connector name)
  4. Generic resolution rules (`ResolutionRules` — `Width × Height`)
  5. `PreferredPrimaryId` (when actively connected) / Primary display (`MainWallpaper`), and automatic `SecondaryWallpaper` on other active monitors
  6. Safe `FallbackWallpaper` (defaults to a built-in OS wallpaper if missing)

---

## Quick Start

### Windows 10 & 11 *(Installer — recommended)*

1. Download **`WallShift-Setup-2.0.0.exe`** (and verify against **`SHA256SUMS.txt`**) from [Releases](https://github.com/Maskuh/WallShift/releases).
2. Run the installer — installs per-user under `%LOCALAPPDATA%\Programs\WallShift`, registers a startup Task Scheduler entry (optional), and starts `WallShift.exe` immediately.
3. **Double-click** the WallShift tray icon (or right-click → **Settings...**), choose your wallpapers, and click **Save & Apply**.

### Ubuntu / Debian *(Linux `.deb` — recommended)*

```bash
sudo apt install ./wallshift_2.0.0_all.deb
systemctl --user enable --now wallshift.service
# Optional (native video wallpapers on GNOME Shell 46-50 Wayland):
gnome-extensions enable wallshift-video@wallshift
```

See [linux/README.md](linux/README.md) for source install (`install.sh`), CLI flags, Sway/KDE/Hyprland notes, and uninstall instructions.

---

## System Tray Menu

| Menu Item | Action |
|---|---|
| `Status: Normal / Fallback` | Displays current mode at a glance |
| `Monitors (N) ▸` | Click any monitor to copy its `ShortId`, or click **`Identify monitors`** to flash ID badges |
| **`Settings...`** | Opens the dark 3-tab Settings UI *(double-click on Windows)* |
| `Refresh wallpapers now` | Forces an immediate re-evaluation and apply |
| `Force fallback wallpaper` | One-click privacy override using your selected fallback image |
| `Pause auto-switching` | Freezes automatic swaps while arranging displays |
| `Hide desktop icons` | Instantly toggles desktop icons (Windows `SHELLDLL_DefView`; Linux DING/Nemo/legacy) |
| `Main monitor wallpaper ▸` | Switches between custom presets (or auto-lists `Photos/`) |
| `Check for updates...` | Opens the GitHub Releases page in your browser (no background polling) |
| `Exit WallShift` | Stops WallShift cleanly (tears down any video hosts) |

---

## Configuration Reference

Stored atomically in `wallshift-config.json` (see [wallshift-config.example.json](wallshift-config.example.json)). Both Windows and Linux share the exact same schema:

| Key | Default | Description |
|---|---|---|
| `MainWallpaper` | `""` | Wallpaper for the primary display |
| `SecondaryWallpaper` | `""` | Automatically applied to other active displays |
| `PreferredPrimaryId` | `""` | Optional `ShortId` / connector name to treat as primary when connected |
| `KnownSecondaryIds` | `[]` | Optional legacy list of secondary monitor IDs |
| `TvMonitorRules` | `[]` | Per-monitor overrides (beat `ResolutionRules`): `[{ "ShortId": "...", "Wallpaper": "..." }]` |
| `ResolutionRules` | `[]` | Resolution overrides: `[{ "Width": 1920, "Height": 1080, "Wallpaper": "..." }]` |
| `MainWallpaperPresets` | `[]` | Named quick-switch entries for the tray menu |
| `AutoFallbackOnUntrustedNetwork` | `true` | Auto-switch to `FallbackWallpaper` on Public/open networks (physical NICs only) |
| `ForceFallbackWallpaper` | `false` | Manually lock all displays to `FallbackWallpaper` |
| `FallbackWallpaper` | OS default | Built-in OS or custom fallback image |
| `PauseAutoSwitching` | `false` | Temporarily suspend automatic rule switching |
| `PauseAnimatedOnFullscreen` | `true` | Pause looping video wallpapers when a fullscreen app/game covers that monitor |
| `DebounceMs` | `150` | Event-coalescing delay in milliseconds |
| `ShowTrayIcon` | `true` | Show the system tray icon (restart to apply) |
| `LogMaxBytes` | `1048576` | Log rotation threshold in bytes (`1 MB`) |

---

## Repository Layout

```text
WallShift/
├── .github/workflows/
│   ├── ci.yml                       # Windows MSVC + PowerShell AST + Linux Python/bash checks
│   └── release.yml                  # Automated v* tag release (.exe + .deb + SHA256SUMS.txt)
├── assets/
│   ├── animated-placeholder.png     # Dark static backdrop placed behind animated wallpapers
│   ├── WallShift.ico                # Multi-size transparent icon (16-256 px)
│   └── wallshift-logo.png           # High-res brand mark
├── legacy/                          # Archived pre-v2.0 PowerShell/WPF implementation
├── linux/
│   ├── gnome-extension/wallshift-video@wallshift/  # GNOME Shell 46-50 Wayland video extension
│   ├── build_deb.sh                 # Debian/Ubuntu .deb builder
│   ├── install.sh / uninstall.sh    # Per-user installer & uninstaller
│   ├── settings_ui.py               # Dark 3-tab GTK3 Settings UI
│   ├── tray.py                      # AyatanaAppIndicator3 top-bar tray icon
│   ├── video_player.py              # GTK4 + GStreamer video wallpaper player
│   ├── wallshift.py                 # Event-driven daemon & multi-backend rule engine
│   └── README.md
├── scripts/
│   └── Manage-WatcherTask.ps1       # Windows Task Scheduler register / unregister helper
├── setup/
│   └── WallShift.iss                # Inno Setup 6 installer & uninstaller
├── src/native/
│   ├── SettingsDialog.h / .cpp      # Native Win32 dark 3-tab Settings UI + WIC thumbnails
│   ├── WallShift.rc                 # Embedded icon & VS_VERSION_INFO resource
│   ├── WallShiftVideo.cpp           # ~209 KB D3D11 + Media Foundation video daemon
│   └── WallShiftWatcher.cpp         # ~432 KB Win32 watcher, tray & rule engine
├── build.ps1                        # One-command Windows native + installer builder
├── wallshift-config.example.json
├── LICENSE                          # All Rights Reserved
└── README.md
```

---

## Building from Source

### Windows *(MSVC 2022 + Inno Setup 6)*
```powershell
.\build.ps1 -Version 2.0.0
```
Produces `dist\WallShift-Setup-2.0.0.exe` and `dist\SHA256SUMS.txt`.

### Linux *(Debian / Ubuntu)*
```bash
./linux/build_deb.sh 2.0.0
```
Produces `dist/wallshift_2.0.0_all.deb`.

---

## Uninstall & Data Safety

- **Windows:** Standard uninstaller under **Settings → Apps → WallShift**. Removes the scheduled task and keeps your `wallshift-config.json` and `Photos\` folder by default behind an unchecked **`Delete all user data`** checkbox.
- **Linux:** `sudo apt remove wallshift` (or `./linux/uninstall.sh`) removes the app while preserving `~/.local/share/wallshift/` user data (pass `--purge` to `./linux/uninstall.sh` to delete user data too).

---

## License

**All Rights Reserved.** Copyright © 2026 Maskuh. See [LICENSE](LICENSE) for full terms.
