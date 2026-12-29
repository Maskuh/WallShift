<div align="center">

<img src="assets/wallshift-logo.png" alt="WallShift logo" width="128" height="128" />

# WallShift

**Fast, event-driven per-monitor wallpaper switching for Windows 10 & 11.**

*Built-in dark Settings UI. Zero polling. Zero heavy runtimes. Zero bloat.*

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=flat-square&logo=windows)
![PowerShell](https://img.shields.io/badge/PowerShell-5.1-5391FE?style=flat-square&logo=powershell)
![Version](https://img.shields.io/badge/version-1.2.0-6366F1?style=flat-square)
![License](https://img.shields.io/badge/license-All%20Rights%20Reserved-F97316?style=flat-square)

</div>

---

## Table of Contents

- [Why Should You Care?](#why-should-you-care)
- [Features](#features)
- [How It Works](#how-it-works)
- [Quick Start](#quick-start)
- [System Tray Menu](#system-tray-menu)
- [Configuration Reference](#configuration-reference)
- [Repository Layout](#repository-layout)
- [Building from Source](#building-from-source)
- [Uninstall & Data Safety](#uninstall--data-safety)
- [Roadmap](#roadmap)
- [License](#license)

---

## Why Should You Care?

Windows makes basic multi-monitor wallpapers surprisingly frustrating:

- Plugging in a laptop dock, TV, or rotated tablet frequently shuffles or resets your wallpapers across displays.
- Built-in slideshow tools don't understand **per-monitor rules** by hardware `ShortId` or exact resolution.
- Most third-party wallpaper managers stay heavy in RAM, bundle unwanted telemetry, or bury simple settings behind clunky wizards.

**WallShift takes the opposite approach:** a single lightweight watcher built directly on Windows' native **`IDesktopWallpaper` COM API** and Win32 window events. It sits quietly at idle using virtually zero CPU, reacts within milliseconds when a display changes, and gives you a clean graphical **Settings UI** right in your system tray so you never have to touch a config file.

---

## Features

- **Per-Monitor Wallpaper Rules** — Assign distinct wallpapers to your primary display, secondary monitors, specific monitors by hardware `ShortId` (TVs, ultrawides), or exact screen resolutions (portrait/landscape panels).
- **Ultra-Light Native Animated Wallpapers (~10 MB RAM)** — Play muted, seamlessly looping videos (`.mp4`, `.mov`, `.wmv`, `.m4v`) using a tiny **209 KB native C++ D3D11 + Windows Media Foundation host (`WallShiftVideo.exe`)** with **zero WPF / zero .NET / zero VLC / zero Chromium** — benchmarked at **~10 MB Task Manager Private Working Set & ~1.2% CPU** at `1600×900 @ 30fps`, with automatic fullscreen pause and a sleek dark WallShift backdrop (`animated-placeholder.png`). Also supports animated `.gif` files.
- **Built-In Dark Settings UI** — Three clean tabs (**Displays**, **Presets & Resolutions**, **Fallback & General**) with image/video pickers, live detected monitor IDs, and instant **Save & Apply**.
- **Event-Driven Architecture** — Listens to `WM_DISPLAYCHANGE`, monitor hot-plug (`GUID_DEVINTERFACE_MONITOR` / `GUID_DISPLAY_DEVICE_ARRIVAL`), sleep resume (`PBT_APMRESUMEAUTO`), Explorer restarts (`TaskbarCreated`), and live config edits — no polling loops.
- **Smart Tray Presets** — Define your own named quick-switch presets in Settings, or simply drop images into `Photos\` and WallShift lists them automatically.
- **Instant Desktop Icon Toggle** — Show or hide Windows desktop icons cleanly via `SHELLDLL_DefView` with no Explorer restart and a live-synced checkmark.
- **Optional Network-Aware Fallback** — Automatically swap to any built-in Windows wallpaper (`C:\Windows\Web\Wallpaper\**`, with live thumbnail preview) or custom image when joining Public/untrusted Wi-Fi networks, or trigger it manually from the tray.
- **Zero Heavy Dependencies** — Pure Windows PowerShell 5.1 + WinForms/C# interop. No Electron, no extra .NET runtime installs, and no wrapped `ps2exe` binaries.
- **Safe Rotating Logging** — Writes `WallShift.log` (max 1 MB, keeping `.old`) in the install folder, or falls back automatically to `%LOCALAPPDATA%\WallShift\WallShift.log` if installed in a read-only location.

---

## How It Works

WallShift runs a clean, deterministic single-loop pipeline whenever something relevant happens:

```mermaid
flowchart LR
    A["Windows Event<br/>(Display / Hot-Plug /<br/>Resume / Config / Network)"] --> B["Debounce<br/>(default 150 ms)"]
    B --> C{"Paused?"}
    C -- Yes --> Z["No-op"]
    C -- No --> D["Resolve Rules<br/>Resolution -> ShortId -><br/>Primary / Secondary -> Fallback"]
    D --> E{"State Changed?"}
    E -- No --> Z
    E -- Yes --> F["IDesktopWallpaper /<br/>WorkerW Animated Host"]
    F --> G["Update Tray Status<br/>& Rotating Log"]
```

- **Priority order (highest wins):**
  1. Manual override (`Force fallback wallpaper`)
  2. Optional untrusted-network fallback (`AutoFallbackOnUntrustedNetwork`)
  3. Exact `ResolutionRules` (`Width × Height`)
  4. Hardware `TvMonitorRules` (`ShortId`)
  5. Primary / `PreferredPrimaryId` (`MainWallpaper`) or `KnownSecondaryIds` (`SecondaryWallpaper`)
  6. Safe `FallbackWallpaper` (auto-defaults to a built-in Windows wallpaper if any target file is missing)

---

## Quick Start

### Option 1 — Installer *(recommended)*

1. Download **`WallShift-Setup-1.2.0.exe`** (and optionally verify it against **`SHA256SUMS.txt`**) from the [Releases](https://github.com/Maskuh/WallShift/releases) page.
2. Run the installer. It installs per-user under `%LOCALAPPDATA%\Programs\WallShift`, registers a Task Scheduler startup entry (optional checkbox), and launches WallShift immediately.
3. **Double-click** the WallShift icon in your system tray (or right-click → **Settings...**), pick your wallpapers, and click **Save & Apply**.

### Option 2 — Run from Source

```powershell
git clone https://github.com/Maskuh/WallShift.git
cd WallShift
powershell -NoProfile -STA -ExecutionPolicy Bypass -File .\src\MonitorWatcher.ps1
```

To jump straight into the Settings window without starting the background watcher:

```powershell
powershell -NoProfile -STA -ExecutionPolicy Bypass -File .\src\MonitorWatcher.ps1 -OpenSettings
```

To apply rules once from the command line:

```powershell
.\src\MonitorWatcher.ps1 -ApplyOnce
```

---

## System Tray Menu

| Menu Item | Action |
|---|---|
| `Status: Normal / Fallback` | Displays current mode at a glance |
| `Monitors ▸` | Lists connected monitors; click any row to copy its `ShortId` to your clipboard |
| **`Settings...`** | Opens the 3-tab dark Settings UI *(also triggered by double-clicking the tray icon)* |
| `Refresh wallpapers now` | Forces an immediate re-evaluation and apply |
| `Force fallback wallpaper` | One-click privacy override using your selected fallback image |
| `Pause auto-switching` | Freezes automatic swaps while arranging displays or presenting |
| `Hide desktop icons` | Instantly toggles desktop icons (no Explorer restart) |
| `Main monitor wallpaper ▸` | Switches between your custom presets (or images inside `Photos\` if none are defined) |
| `Exit WallShift` | Stops the tray watcher cleanly |

---

## Configuration Reference

Everything can be managed from the **Settings UI** — you never have to edit JSON by hand. Behind the scenes, settings are stored atomically in `wallshift-config.json` (see [wallshift-config.example.json](wallshift-config.example.json)):

| Key | Default | Description |
|---|---|---|
| `MainWallpaper` | `""` | Wallpaper for the primary display |
| `SecondaryWallpaper` | `""` | Wallpaper for secondary displays in `KnownSecondaryIds` |
| `PreferredPrimaryId` | `""` | Optional `ShortId` to treat as main even across temporary display swaps |
| `KnownSecondaryIds` | `[]` | Array of monitor `ShortId` strings |
| `TvMonitorRules` | `[]` | Per-monitor overrides: `[{ "ShortId": "...", "Wallpaper": "..." }]` |
| `ResolutionRules` | `[]` | Exact resolution overrides: `[{ "Width": 1920, "Height": 1080, "Wallpaper": "..." }]` |
| `MainWallpaperPresets` | `[]` | Named quick-switch entries for the tray menu (`[{ "Label": "...", "Wallpaper": "..." }]`) |
| `AutoFallbackOnUntrustedNetwork` | `true` | Automatically switch to `FallbackWallpaper` on Public/untrusted Wi-Fi |
| `ForceFallbackWallpaper` | `false` | Manually lock all displays to `FallbackWallpaper` |
| `FallbackWallpaper` | `C:\Windows\Web\Wallpaper\Windows\img19.jpg` | Built-in Windows or custom fallback image |
| `PauseAutoSwitching` | `false` | Temporarily suspend automatic rule switching |
| `PauseAnimatedOnFullscreen` | `true` | Automatically pause looping video wallpapers when a fullscreen app or game covers that monitor |
| `DebounceMs` | `150` | Event-coalescing delay in milliseconds |
| `ShowTrayIcon` | `true` | Show the system tray icon (restart to apply) |
| `LogMaxBytes` | `1048576` | Log rotation threshold in bytes (`1 MB`) |

> **Tip:** Paths inside `Photos\` can be saved as relative paths (e.g., `Photos\main.png`) so your config stays portable. Saving manual edits to `wallshift-config.json` reloads automatically.

---

## Repository Layout

```text
WallShift/
├── .github/workflows/
│   └── ci.yml                       # Automated PowerShell AST & C# compile checks
├── assets/
│   ├── animated-placeholder.png     # Static dark backdrop placed behind animated wallpapers
│   ├── WallShift.ico                # Multi-size transparent app icon (16-256 px)
│   └── wallshift-logo.png           # High-res README mark
├── scripts/
│   └── Manage-WatcherTask.ps1       # Task Scheduler register / unregister helper
├── setup/
│   └── WallShift.iss                # Inno Setup 6 installer & uninstaller script
├── src/
│   ├── native/
│   │   └── WallShiftVideo.cpp       # ~209 KB native C++ D3D11 + Media Foundation video host (~10 MB RAM)
│   ├── AnimatedWallpaper.ps1        # Spawns WallShiftVideo.exe daemon (+ .gif & WPF fallback)
│   ├── MonitorWatcher.ps1           # Core event watcher, rule engine & tray icon
│   ├── SettingsUI.ps1               # Dark 3-tab WinForms Settings window
│   └── Start-MonitorWatcher.vbs     # Hidden Task Scheduler startup wrapper
├── build.ps1                        # One-command installer + SHA256SUMS builder
├── wallshift-config.example.json    # Starter configuration template
├── LICENSE                          # All Rights Reserved
└── README.md
```

---

## Building from Source

Requires [Inno Setup 6](https://jrsoftware.org/isinfo.php) on Windows:

```powershell
.\build.ps1 -Version 1.2.0
```

Produces:
- `dist\WallShift-Setup-1.2.0.exe`
- `dist\SHA256SUMS.txt`

*(The `dist/`, `Photos/`, and `wallshift-config.json` paths are gitignored so personal artwork and compiled artifacts never pollute git history.)*

---

## Uninstall & Data Safety

WallShift installs a standard Windows uninstaller accessible from **Settings → Apps → Installed apps → WallShift** (or **Start Menu → WallShift → Uninstall WallShift**).

- Automatically stops and removes the **WallShift Watcher** scheduled task (supporting both `\WallShift\` and root `\` fallback paths).
- Presents an explicit **`Delete all user data (config, logs, and Photos folder)`** checkbox — **unchecked by default** — so upgrades and reinstalls never wipe your personal settings or wallpapers.
- Silent uninstalls always preserve user data.

---

## Roadmap

- [ ] Cross-platform **Linux** edition (Python 3 backend for `xrandr` / `wlr-randr` / `hyprctl`, KDE / Hyprland / Sway / GNOME composite canvas, and `nmcli` network awareness) reusing the same `wallshift-config.json` schema.
- [ ] Optional code signing in CI for zero SmartScreen warnings.
- [ ] Screenshots / GIF preview inside README.

---

## License

**All Rights Reserved.** Copyright © 2026 Maskuh. See [LICENSE](LICENSE) for full terms.
