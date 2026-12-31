#!/usr/bin/env python3
"""
WallShift for Linux — ultra-lightweight, event-driven per-monitor wallpaper manager.

Shares the exact same wallshift-config.json schema as WallShift for Windows.
Backends:
  - GNOME (Wayland/X11): Mutter DisplayConfig D-Bus + composite spanned canvas
  - KDE Plasma:          qdbus6/qdbus PlasmaShell evaluateScript
  - Sway (Wayland):      swaymsg output <name> bg <path> fill
  - Hyprland (Wayland):  hyprctl hyprpaper
  - X11 generic:         xrandr + feh

Usage:
  wallshift.py                 # Run event-driven daemon (D-Bus + file watch)
  wallshift.py --apply-once    # Apply rules once and exit
  wallshift.py --list-monitors # Show detected monitors and IDs
  wallshift.py --status        # Print current state summary as JSON
  wallshift.py --toggle-fallback
  wallshift.py --toggle-pause
"""

from __future__ import annotations

import argparse
import dataclasses
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

ANIMATED_EXTS = {".mp4", ".mov", ".wmv", ".m4v", ".gif"}
IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".bmp", ".webp"}
DEFAULT_LOG_MAX_BYTES = 1048576

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent


# ------------------------------------------------------------
# Logging (with rotation)
# ------------------------------------------------------------

class Logger:
    def __init__(self, log_path: Path, max_bytes: int = DEFAULT_LOG_MAX_BYTES, console: bool = False):
        self.log_path = log_path
        self.max_bytes = max_bytes
        self.console = console

    def write(self, message: str) -> None:
        ts = time.strftime("%Y-%m-%d %H:%M:%S")
        ms = int((time.time() % 1) * 1000)
        line = f"[{ts}.{ms:03d}] {message}"
        if self.console:
            print(line, flush=True)
        try:
            self.log_path.parent.mkdir(parents=True, exist_ok=True)
            if self.max_bytes > 0 and self.log_path.exists() and self.log_path.stat().st_size >= self.max_bytes:
                old = self.log_path.with_suffix(self.log_path.suffix + ".old")
                self.log_path.replace(old)
            with self.log_path.open("a", encoding="utf-8") as fh:
                fh.write(line + "\n")
        except OSError:
            pass


def resolve_log_path(base_dir: Path) -> Path:
    candidate = base_dir / "WallShift.log"
    try:
        base_dir.mkdir(parents=True, exist_ok=True)
        probe = base_dir / ".ws_write_probe"
        probe.write_text("x", encoding="utf-8")
        probe.unlink(missing_ok=True)
        return candidate
    except OSError:
        state_dir = Path(os.environ.get("XDG_STATE_HOME", Path.home() / ".local/state")) / "wallshift"
        state_dir.mkdir(parents=True, exist_ok=True)
        return state_dir / "WallShift.log"


# ------------------------------------------------------------
# Config (shared schema with Windows wallshift-config.json)
# ------------------------------------------------------------

def find_default_linux_fallback() -> str:
    candidates = [
        "/usr/share/backgrounds/warty-final-ubuntu.png",
        "/usr/share/backgrounds/ubuntu-default-greyscale-wallpaper.png",
    ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    bg_root = Path("/usr/share/backgrounds")
    if bg_root.is_dir():
        for p in sorted(bg_root.rglob("*")):
            if p.is_file() and p.suffix.lower() in IMAGE_EXTS:
                return str(p)
    return ""


def find_animated_backdrop(base_dir: Path, fallback_static: str) -> str:
    for cand in (
        base_dir / "assets" / "animated-placeholder.png",
        Path("/usr/share/wallshift/assets/animated-placeholder.png"),
        REPO_ROOT / "assets" / "animated-placeholder.png",
        base_dir / "Photos" / "animated-placeholder.png",
    ):
        if cand.is_file():
            return str(cand)
    return fallback_static


def default_config() -> dict[str, Any]:
    return {
        "AutoFallbackOnUntrustedNetwork": True,
        "ForceFallbackWallpaper": False,
        "PauseAutoSwitching": False,
        "PauseAnimatedOnFullscreen": True,
        "FallbackWallpaper": find_default_linux_fallback(),
        "MainWallpaper": "",
        "SecondaryWallpaper": "",
        "PreferredPrimaryId": "",
        "KnownSecondaryIds": [],
        "TvMonitorRules": [],
        "ResolutionRules": [],
        "MainWallpaperPresets": [],
        "DebounceMs": 150,
        "ShowTrayIcon": True,
        "LogMaxBytes": DEFAULT_LOG_MAX_BYTES,
    }


def resolve_asset_path(base_dir: Path, value: str) -> str:
    if not value or not value.strip():
        return ""
    norm = os.path.expanduser(os.path.expandvars(value.strip().replace("\\", os.sep)))
    p = Path(norm)
    if p.is_absolute():
        return str(p)
    return str((base_dir / p).resolve())


def load_config(config_path: Path, logger: Logger) -> dict[str, Any]:
    cfg = default_config()
    if not config_path.is_file():
        return cfg
    try:
        raw = json.loads(config_path.read_text(encoding="utf-8"))
        section = raw.get("Wallpaper") if isinstance(raw, dict) else None
        if isinstance(section, dict):
            for k, v in section.items():
                if v is not None:
                    cfg[k] = v
        # Normalize single-object rules exported by PowerShell 5.1 ConvertTo-Json
        for list_key in ("TvMonitorRules", "ResolutionRules", "MainWallpaperPresets", "KnownSecondaryIds"):
            val = cfg.get(list_key)
            if isinstance(val, dict):
                cfg[list_key] = [val]
            elif not isinstance(val, list):
                cfg[list_key] = []
    except Exception as exc:
        logger.write(f"WARNING: Invalid config {config_path} ({exc}); using defaults.")
    return cfg


def save_config(config_path: Path, wallpaper_cfg: dict[str, Any]) -> None:
    full: dict[str, Any] = {}
    if config_path.is_file():
        try:
            loaded = json.loads(config_path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                full = loaded
        except Exception:
            pass
    full["Wallpaper"] = wallpaper_cfg
    config_path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(dir=str(config_path.parent), suffix=".tmp")
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            json.dump(full, fh, indent=4)
            fh.write("\n")
        os.replace(tmp_name, config_path)
    finally:
        if os.path.exists(tmp_name):
            os.unlink(tmp_name)


def is_animated(path: str) -> bool:
    return bool(path) and Path(path).suffix.lower() in ANIMATED_EXTS


# ------------------------------------------------------------
# Monitor Data Model & Detection
# ------------------------------------------------------------

@dataclasses.dataclass
class Monitor:
    connector: str
    short_id: str
    x: int
    y: int
    width: int
    height: int
    is_primary: bool
    scale: float = 1.0
    vendor: str = ""
    product: str = ""

    @property
    def phys_width(self) -> int:
        return max(1, int(round(self.width * self.scale)))

    @property
    def phys_height(self) -> int:
        return max(1, int(round(self.height * self.scale)))


def _has_live_sway() -> bool:
    sock = os.environ.get("SWAYSOCK", "")
    return bool(sock) and os.path.exists(sock)


def detect_desktop() -> str:
    de = (os.environ.get("XDG_CURRENT_DESKTOP") or "").lower()
    session = (os.environ.get("XDG_SESSION_TYPE") or "").lower()
    if "sway" in de and _has_live_sway():
        return "sway"
    if "gnome" in de or "ubuntu" in de:
        return "gnome"
    if "kde" in de or "plasma" in de:
        return "kde"
    if "hyprland" in de or os.environ.get("HYPRLAND_INSTANCE_SIGNATURE"):
        return "hyprland"
    if _has_live_sway():
        return "sway"
    if "sway" in de:
        # Stale XDG_CURRENT_DESKTOP=sway after closing nested Sway inside GNOME
        if shutil.which("gsettings") and shutil.which("gnome-shell"):
            return "gnome"
        return "sway"
    if session == "x11":
        return "x11"
    return "unknown"


def _run_json(cmd: list[str]) -> Any:
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=5)
    if res.returncode != 0 or not res.stdout.strip():
        return None
    return json.loads(res.stdout)


def get_monitors_gnome() -> list[Monitor]:
    try:
        from gi.repository import Gio
        bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
        res = bus.call_sync(
            "org.gnome.Mutter.DisplayConfig",
            "/org/gnome/Mutter/DisplayConfig",
            "org.gnome.Mutter.DisplayConfig",
            "GetCurrentState",
            None,
            None,
            Gio.DBusCallFlags.NONE,
            3000,
            None,
        )
        _serial, raw_monitors, raw_logical, _props = res.unpack()
        mode_map: dict[str, tuple[int, int, str, str]] = {}
        for spec, modes, _mprops in raw_monitors:
            connector, vendor, product, _serial_no = spec
            cur_w, cur_h = 0, 0
            for mode in modes:
                _mid, mw, mh, _freq, _pref_s, _supp_s, mode_props = mode
                if mode_props.get("is-current"):
                    cur_w, cur_h = int(mw), int(mh)
                    break
            mode_map[connector] = (cur_w, cur_h, vendor, product)

        out: list[Monitor] = []
        for lx, ly, scale, transform, primary, attached, _lprops in raw_logical:
            if not attached:
                continue
            conn, vendor, product, _sn = attached[0]
            mw, mh, mv, mp = mode_map.get(conn, (0, 0, vendor, product))
            # Handle 90/270 degree rotation transforms (1, 3, 5, 7)
            if transform in (1, 3, 5, 7):
                mw, mh = mh, mw
            lw = mw if mw > 0 else int(round(1920 / max(scale, 0.25)))
            lh = mh if mh > 0 else int(round(1080 / max(scale, 0.25)))
            # Use logical width/height divided by scale only when Mutter reports physical mode
            logical_w = max(1, int(round(lw / max(scale, 0.25))))
            logical_h = max(1, int(round(lh / max(scale, 0.25))))
            v_raw = mv.strip()
            p_raw = mp.strip()
            v_low = v_raw.lower()
            p_low = p_raw.lower()
            is_generic_virtual = (
                v_low in ("", "unknown", "metavendor")
                and p_low in ("", "unknown", "virtual remote monitor", "virtual monitor", "default monitor")
            ) or "virtual" in p_low or "remote monitor" in p_low
            if is_generic_virtual:
                short_id = conn
            else:
                v_clean = "" if v_low in ("", "unknown") else v_raw
                p_clean = "" if p_low in ("", "unknown") else p_raw
                short_id = f"{v_clean}{p_clean}" if (v_clean or p_clean) else conn
            out.append(Monitor(
                connector=conn,
                short_id=short_id,
                x=int(lx),
                y=int(ly),
                width=logical_w,
                height=logical_h,
                is_primary=bool(primary),
                scale=float(scale),
                vendor=mv,
                product=mp,
            ))

        # Disambiguate any duplicate ShortIds (e.g. two identical physical displays)
        counts: dict[str, int] = {}
        for m in out:
            counts[m.short_id] = counts.get(m.short_id, 0) + 1
        for m in out:
            if counts[m.short_id] > 1:
                m.short_id = m.connector
        return out
    except Exception:
        return get_monitors_xrandr()


def get_monitors_sway() -> list[Monitor]:
    data = _run_json(["swaymsg", "-t", "get_outputs", "-r"])
    if not isinstance(data, list):
        return []
    out: list[Monitor] = []
    for o in data:
        if not o.get("active"):
            continue
        rect = o.get("rect", {})
        name = str(o.get("name", ""))
        out.append(Monitor(
            connector=name,
            short_id=name,
            x=int(rect.get("x", 0)),
            y=int(rect.get("y", 0)),
            width=int(rect.get("width", 1)),
            height=int(rect.get("height", 1)),
            is_primary=bool(o.get("focused")),
            scale=float(o.get("scale", 1.0)),
            vendor=str(o.get("make", "")),
            product=str(o.get("model", "")),
        ))
    return out


def get_monitors_hyprland() -> list[Monitor]:
    data = _run_json(["hyprctl", "monitors", "-j"])
    if not isinstance(data, list):
        return []
    out: list[Monitor] = []
    for i, m in enumerate(data):
        name = str(m.get("name", ""))
        out.append(Monitor(
            connector=name,
            short_id=name,
            x=int(m.get("x", 0)),
            y=int(m.get("y", 0)),
            width=int(m.get("width", 1)),
            height=int(m.get("height", 1)),
            is_primary=(i == 0 or bool(m.get("focused"))),
            scale=float(m.get("scale", 1.0)),
            vendor=str(m.get("make", "")),
            product=str(m.get("model", "")),
        ))
    return out


def get_monitors_xrandr() -> list[Monitor]:
    if not shutil.which("xrandr"):
        return []
    res = subprocess.run(["xrandr", "--query"], capture_output=True, text=True, timeout=5)
    if res.returncode != 0:
        return []
    import re
    pat = re.compile(r"^(\S+)\s+connected\s+(primary\s+)?(\d+)x(\d+)\+(-?\d+)\+(-?\d+)")
    out: list[Monitor] = []
    for line in res.stdout.splitlines():
        m = pat.match(line)
        if not m:
            continue
        conn, prim, w, h, x, y = m.groups()
        out.append(Monitor(
            connector=conn,
            short_id=conn,
            x=int(x),
            y=int(y),
            width=int(w),
            height=int(h),
            is_primary=bool(prim),
        ))
    if out and not any(m.is_primary for m in out):
        out[0].is_primary = True
    return out


def get_monitors(backend: str) -> list[Monitor]:
    if backend == "gnome":
        return get_monitors_gnome()
    if backend == "sway":
        return get_monitors_sway()
    if backend == "hyprland":
        return get_monitors_hyprland()
    return get_monitors_xrandr()


# ------------------------------------------------------------
# Network Trust Check (NetworkManager via nmcli)
# ------------------------------------------------------------

def check_network_state() -> dict[str, Any]:
    if not shutil.which("nmcli"):
        return {"use_fallback": False, "reason": "nmcli not available", "summary": "unknown"}
    try:
        res = subprocess.run(
            ["nmcli", "-t", "-f", "NAME,TYPE,DEVICE,STATE", "connection", "show", "--active"],
            capture_output=True, text=True, timeout=5,
        )
        if res.returncode != 0:
            return {"use_fallback": False, "reason": "nmcli query failed", "summary": "unknown"}
        active = []
        for line in res.stdout.splitlines():
            parts = line.split(":")
            if len(parts) < 4:
                continue
            name, ctype, dev, state = parts[0], parts[1], parts[2], parts[3]
            if state != "activated" or ctype in ("loopback", "bridge", "tun", "tap"):
                continue
            active.append((name, ctype, dev))

        if not active:
            return {"use_fallback": True, "reason": "No active physical network", "summary": "Offline"}

        use_fallback = False
        reasons: list[str] = []
        details: list[str] = []

        for name, ctype, dev in active:
            if ctype == "802-3-ethernet":
                details.append(f"{dev}:{name}=Private(eth)")
                continue
            if ctype == "802-11-wireless":
                sec = subprocess.run(
                    ["nmcli", "-g", "802-11-wireless-security.key-mgmt", "connection", "show", name],
                    capture_output=True, text=True, timeout=5,
                )
                key_mgmt = sec.stdout.strip()
                if not key_mgmt or key_mgmt == "none":
                    use_fallback = True
                    reasons.append(f"Open Wi-Fi '{name}'")
                    details.append(f"{dev}:{name}=Open")
                else:
                    details.append(f"{dev}:{name}=Secured({key_mgmt})")
            else:
                details.append(f"{dev}:{name}={ctype}")

        return {
            "use_fallback": use_fallback,
            "reason": "; ".join(reasons) if use_fallback else "All active networks trusted",
            "summary": ", ".join(details),
        }
    except Exception as exc:
        return {"use_fallback": False, "reason": str(exc), "summary": "unknown"}


# ------------------------------------------------------------
# Rule Engine (matches Windows WallShift v1.2.0 priority)
# ------------------------------------------------------------

def resolve_assignments(
    cfg: dict[str, Any],
    base_dir: Path,
    monitors: list[Monitor],
    network: dict[str, Any],
) -> tuple[bool, str, dict[str, str], str]:
    fallback_raw = str(cfg.get("FallbackWallpaper", ""))
    fallback_path = resolve_asset_path(base_dir, fallback_raw)
    if not fallback_path or not os.path.isfile(fallback_path):
        fallback_path = find_default_linux_fallback()
    fallback_static = find_default_linux_fallback() if is_animated(fallback_path) else fallback_path

    main_path = resolve_asset_path(base_dir, str(cfg.get("MainWallpaper", "")))
    if not main_path or not os.path.isfile(main_path):
        main_path = fallback_path

    sec_raw = str(cfg.get("SecondaryWallpaper", ""))
    sec_path = resolve_asset_path(base_dir, sec_raw)
    has_sec = bool(sec_raw.strip()) and bool(sec_path) and os.path.isfile(sec_path)
    if not has_sec:
        sec_path = fallback_path

    pref_id = str(cfg.get("PreferredPrimaryId", "") or "").strip()
    known_sec = {str(x) for x in cfg.get("KnownSecondaryIds", [])}

    tv_rules: list[tuple[str, str]] = []
    for r in cfg.get("TvMonitorRules", []):
        if isinstance(r, dict) and r.get("ShortId"):
            wp = resolve_asset_path(base_dir, str(r.get("Wallpaper", "")))
            if wp and os.path.isfile(wp):
                tv_rules.append((str(r["ShortId"]), wp))

    res_rules: list[tuple[int, int, str]] = []
    for r in cfg.get("ResolutionRules", []):
        if isinstance(r, dict):
            try:
                rw, rh = int(r["Width"]), int(r["Height"])
            except (KeyError, ValueError, TypeError):
                continue
            wp = resolve_asset_path(base_dir, str(r.get("Wallpaper", "")))
            if wp and os.path.isfile(wp):
                res_rules.append((rw, rh, wp))

    force_fb = bool(cfg.get("ForceFallbackWallpaper", False))
    auto_fb = bool(cfg.get("AutoFallbackOnUntrustedNetwork", True))
    if force_fb:
        return True, "Manual override", {m.connector: fallback_static for m in monitors}, fallback_static
    if auto_fb and network.get("use_fallback"):
        return True, str(network.get("reason", "Untrusted network")), {m.connector: fallback_static for m in monitors}, fallback_static

    def matches_res_rule(mon: Monitor) -> str | None:
        for rw, rh, wp in res_rules:
            if (mon.phys_width == rw and mon.phys_height == rh) or (mon.width == rw and mon.height == rh):
                return wp
        return None

    # Check whether PreferredPrimaryId is connected and not a resolution-rule device
    pref_active = False
    if pref_id:
        for m in monitors:
            if pref_id in (m.short_id, m.connector) and matches_res_rule(m) is None:
                pref_active = True
                break

    assignments: dict[str, str] = {}
    for m in monitors:
        wp = None
        # Specific per-monitor rules take priority over generic resolution rules.
        for sid, rwp in tv_rules:
            if sid in (m.short_id, m.connector):
                wp = rwp
                break
        if wp is None:
            wp = matches_res_rule(m)
        if wp is None:
            if pref_active:
                if pref_id in (m.short_id, m.connector):
                    wp = main_path
                elif has_sec or (m.short_id in known_sec) or (m.connector in known_sec):
                    wp = sec_path
                else:
                    wp = fallback_path
            elif m.is_primary:
                wp = main_path
            elif has_sec or (m.short_id in known_sec) or (m.connector in known_sec):
                wp = sec_path
            else:
                wp = fallback_path
        assignments[m.connector] = wp

    return False, "", assignments, fallback_static


# ------------------------------------------------------------
# Wallpaper Backends + Optional Animated Video Host (mpvpaper)
# ------------------------------------------------------------

class AnimatedHosts:
    def __init__(self, logger: Logger):
        self.logger = logger
        self.procs: dict[str, tuple[str, subprocess.Popen[bytes]]] = {}
        self.paused: set[str] = set()
        self.has_mpvpaper = bool(shutil.which("mpvpaper"))

    def stop(self, connector: str) -> None:
        self.paused.discard(connector)
        entry = self.procs.pop(connector, None)
        if not entry:
            return
        _path, proc = entry
        try:
            if proc.poll() is None:
                try:
                    os.kill(proc.pid, signal.SIGCONT)
                except Exception:
                    pass
                proc.terminate()
                proc.wait(timeout=1.5)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass

    def stop_all(self) -> None:
        for conn in list(self.procs.keys()):
            self.stop(conn)

    def set_video(self, connector: str, path: str) -> bool:
        if not self.has_mpvpaper:
            return False
        ex = self.procs.get(connector)
        if ex and ex[0] == path and ex[1].poll() is None:
            return True
        self.stop(connector)
        try:
            proc = subprocess.Popen(
                ["mpvpaper", "-o", "no-audio loop-file=inf panscan=1.0", connector, path],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            self.procs[connector] = (path, proc)
            self.paused.discard(connector)
            return True
        except Exception as exc:
            self.logger.write(f"ERROR launching mpvpaper for {connector}: {exc}")
            return False

    def _is_fullscreen_on_output(self, backend: str, connector: str) -> bool:
        if backend == "sway":
            tree = _run_json(["swaymsg", "-t", "get_tree"])
            if not isinstance(tree, dict):
                return False

            def _walk_output(node: dict[str, Any], in_target: bool) -> bool:
                cur_target = in_target or (node.get("type") == "output" and node.get("name") == connector)
                if cur_target and int(node.get("fullscreen_mode", 0) or 0) == 1:
                    return True
                for child in node.get("nodes", []) + node.get("floating_nodes", []):
                    if isinstance(child, dict) and _walk_output(child, cur_target):
                        return True
                return False

            return _walk_output(tree, False)
        if backend == "hyprland":
            win = _run_json(["hyprctl", "activewindow", "-j"])
            if isinstance(win, dict) and win.get("fullscreen"):
                mon = _run_json(["hyprctl", "monitors", "-j"])
                if isinstance(mon, list):
                    for m in mon:
                        if m.get("name") == connector and m.get("focused"):
                            return True
            return False
        if shutil.which("xprop") and os.environ.get("DISPLAY"):
            try:
                active = subprocess.run(
                    ["xprop", "-root", "_NET_ACTIVE_WINDOW"],
                    capture_output=True, text=True, timeout=2,
                )
                parts = active.stdout.strip().split()
                if parts and parts[-1].startswith("0x") and parts[-1] != "0x0":
                    state = subprocess.run(
                        ["xprop", "-id", parts[-1], "_NET_WM_STATE"],
                        capture_output=True, text=True, timeout=2,
                    )
                    return "_NET_WM_STATE_FULLSCREEN" in state.stdout
            except Exception:
                return False
        return False

    def update_fullscreen_pause(self, backend: str, pause_enabled: bool) -> None:
        if not self.procs:
            return
        for conn, (_path, proc) in list(self.procs.items()):
            if proc.poll() is not None:
                self.procs.pop(conn, None)
                self.paused.discard(conn)
                continue
            should_pause = pause_enabled and self._is_fullscreen_on_output(backend, conn)
            try:
                if should_pause and conn not in self.paused:
                    os.kill(proc.pid, signal.SIGSTOP)
                    self.paused.add(conn)
                elif not should_pause and conn in self.paused:
                    os.kill(proc.pid, signal.SIGCONT)
                    self.paused.discard(conn)
            except Exception:
                pass


def _set_gnome_uri(uri: str, options: str) -> None:
    for key in ("picture-uri", "picture-uri-dark"):
        subprocess.run(["gsettings", "set", "org.gnome.desktop.background", key, uri], check=False)
    subprocess.run(["gsettings", "set", "org.gnome.desktop.background", "picture-options", options], check=False)


def _apply_gnome(monitors: list[Monitor], assignments: dict[str, str], static_fallback: str, base_dir: Path) -> None:
    if not monitors:
        return
    if len(monitors) == 1:
        wp = assignments.get(monitors[0].connector, static_fallback)
        if wp and os.path.isfile(wp):
            uri = Path(wp).resolve().as_uri()
            _set_gnome_uri(uri, "zoom")
        return

    # Multi-monitor GNOME requires one composite spanned image
    from PIL import Image, ImageOps
    min_x = min(m.x for m in monitors)
    min_y = min(m.y for m in monitors)
    max_x = max(m.x + m.phys_width for m in monitors)
    max_y = max(m.y + m.phys_height for m in monitors)
    canvas_w = max(1, max_x - min_x)
    canvas_h = max(1, max_y - min_y)

    canvas = Image.new("RGB", (canvas_w, canvas_h), (16, 18, 25))
    for m in monitors:
        wp = assignments.get(m.connector, static_fallback)
        if not wp or not os.path.isfile(wp):
            continue
        try:
            with Image.open(wp) as src:
                tile = ImageOps.fit(src.convert("RGB"), (m.phys_width, m.phys_height), method=Image.Resampling.LANCZOS)
                canvas.paste(tile, (m.x - min_x, m.y - min_y))
        except Exception:
            pass

    cache_dir = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "wallshift"
    cache_dir.mkdir(parents=True, exist_ok=True)
    out_path = cache_dir / "gnome_composite.png"
    canvas.save(out_path, format="PNG")
    _set_gnome_uri(out_path.resolve().as_uri(), "spanned")


def _kill_swaybg_for_output(connector: str) -> None:
    if not shutil.which("pkill"):
        return
    # Terminate any previous swaybg instance managing this exact connector
    subprocess.run(
        ["pkill", "-f", f"swaybg -o {connector} "],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=False,
    )


def _apply_sway(monitors: list[Monitor], assignments: dict[str, str]) -> None:
    if shutil.which("swaybg"):
        for m in monitors:
            wp = assignments.get(m.connector)
            if wp and os.path.isfile(wp):
                _kill_swaybg_for_output(m.connector)
                # Direct exec with argv bypasses Sway's command parser completely,
                # so '&', spaces, quotes, and any valid filename work reliably.
                subprocess.Popen(
                    ["swaybg", "-o", m.connector, "-i", wp, "-m", "fill"],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    start_new_session=True,
                )
        return

    # Fallback if swaybg binary is not installed separately
    for m in monitors:
        wp = assignments.get(m.connector)
        if wp and os.path.isfile(wp):
            safe_wp = wp.replace("\\", "\\\\").replace("'", "'\\''")
            subprocess.run(["swaymsg", "--", "output", m.connector, "bg", f"'{safe_wp}'", "fill"], check=False)


def _apply_hyprland(monitors: list[Monitor], assignments: dict[str, str]) -> None:
    for m in monitors:
        wp = assignments.get(m.connector)
        if wp and os.path.isfile(wp):
            subprocess.run(["hyprctl", "hyprpaper", "preload", wp], check=False)
            subprocess.run(["hyprctl", "hyprpaper", "wallpaper", f"{m.connector},{wp}"], check=False)


def _apply_kde(monitors: list[Monitor], assignments: dict[str, str]) -> None:
    qdbus = shutil.which("qdbus6") or shutil.which("qdbus")
    if not qdbus:
        return
    # Apply via Plasma desktop index matching monitor order
    lines = ["var allDesktops = desktops();"]
    for idx, m in enumerate(monitors):
        wp = assignments.get(m.connector)
        if not wp or not os.path.isfile(wp):
            continue
        uri = json.dumps(Path(wp).resolve().as_uri())
        lines.append(
            f"if ({idx} < allDesktops.length) {{ "
            f"var d = allDesktops[{idx}]; "
            f"d.wallpaperPlugin = 'org.kde.image'; "
            f"d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General']; "
            f"d.writeConfig('Image', {uri}); }}"
        )
    subprocess.run([qdbus, "org.kde.plasmashell", "/PlasmaShell", "org.kde.PlasmaShell.evaluateScript", "\n".join(lines)], check=False)


def _apply_x11(monitors: list[Monitor], assignments: dict[str, str]) -> None:
    if shutil.which("feh"):
        files = [assignments[m.connector] for m in monitors if assignments.get(m.connector)]
        if files:
            subprocess.run(["feh", "--no-fehbg", "--bg-fill", *files], check=False)


# ------------------------------------------------------------
# Desktop Icon Toggle (GNOME DING / Nemo / Legacy)
# ------------------------------------------------------------

def _detect_icon_schema() -> tuple[str, list[str]] | None:
    if not shutil.which("gsettings"):
        return None
    try:
        res = subprocess.run(["gsettings", "list-schemas"], capture_output=True, text=True, timeout=3)
        schemas = set(res.stdout.splitlines())
    except Exception:
        return None
    if "org.gnome.shell.extensions.ding" in schemas:
        return ("org.gnome.shell.extensions.ding", ["show-home", "show-volumes", "show-trash"])
    if "org.nemo.desktop" in schemas:
        return ("org.nemo.desktop", ["show-desktop-icons"])
    if "org.gnome.desktop.background" in schemas:
        try:
            keys = subprocess.run(
                ["gsettings", "list-keys", "org.gnome.desktop.background"],
                capture_output=True, text=True, timeout=2,
            ).stdout.splitlines()
            if "show-desktop-icons" in keys:
                return ("org.gnome.desktop.background", ["show-desktop-icons"])
        except Exception:
            pass
    return None


def are_desktop_icons_visible() -> bool:
    info = _detect_icon_schema()
    if not info:
        return True
    schema, keys = info
    try:
        res = subprocess.run(["gsettings", "get", schema, keys[0]], capture_output=True, text=True, timeout=2)
        return res.stdout.strip().lower() != "false"
    except Exception:
        return True


def toggle_desktop_icons() -> bool:
    info = _detect_icon_schema()
    if not info:
        return False
    schema, keys = info
    target = "false" if are_desktop_icons_visible() else "true"
    for k in keys:
        try:
            subprocess.run(["gsettings", "set", schema, k, target], check=False, timeout=2)
        except Exception:
            pass
    return True


def show_identify_overlays(monitors: list[Monitor], duration_ms: int = 2200, use_main_loop: bool = True) -> None:
    if not monitors or not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        return
    try:
        import gi
        gi.require_version("Gtk", "3.0")
        gi.require_version("Gdk", "3.0")
        from gi.repository import Gdk, GLib, Gtk

        css = Gtk.CssProvider()
        css.load_from_data(
            b"window.ws-id { background-color: rgba(18, 20, 26, 0.92); border: 2px solid #6366f1; border-radius: 12px; }"
            b"label.ws-id-num { color: #818cf8; font-size: 32px; font-weight: 800; }"
            b"label.ws-id-text { color: #f8fafc; font-size: 16px; font-weight: 700; }"
            b"label.ws-id-sub { color: #94a3b8; font-size: 12px; }"
        )
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

        wins: list[Gtk.Window] = []
        for idx, m in enumerate(monitors, start=1):
            w = Gtk.Window(type=Gtk.WindowType.POPUP)
            w.get_style_context().add_class("ws-id")
            w.set_decorated(False)
            w.set_keep_above(True)
            w.set_skip_taskbar_hint(True)
            w.set_accept_focus(False)
            w.set_app_paintable(True)
            box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2)
            box.set_border_width(14)
            lbl_num = Gtk.Label(label=str(idx))
            lbl_num.get_style_context().add_class("ws-id-num")
            lbl_id = Gtk.Label(label=m.short_id)
            lbl_id.get_style_context().add_class("ws-id-text")
            prim = " · Primary" if m.is_primary else ""
            lbl_sub = Gtk.Label(label=f"{m.phys_width}x{m.phys_height}{prim}")
            lbl_sub.get_style_context().add_class("ws-id-sub")
            box.pack_start(lbl_num, False, False, 0)
            box.pack_start(lbl_id, False, False, 0)
            box.pack_start(lbl_sub, False, False, 0)
            w.add(box)
            w.move(m.x + 28, m.y + 42)
            w.show_all()
            wins.append(w)

        def _close() -> bool:
            for win in wins:
                try:
                    win.destroy()
                except Exception:
                    pass
            if use_main_loop and Gtk.main_level() > 0:
                Gtk.main_quit()
            return False

        GLib.timeout_add(duration_ms, _close)
        if use_main_loop:
            Gtk.main()
    except Exception:
        pass


# ------------------------------------------------------------
# Controller
# ------------------------------------------------------------

class WallShiftLinux:
    def __init__(self, base_dir: Path, config_path: Path, console: bool = False):
        self.base_dir = base_dir
        self.config_path = config_path
        self.backend = detect_desktop()
        self.log_path = resolve_log_path(base_dir)
        self.logger = Logger(self.log_path, console=console)
        self.animated = AnimatedHosts(self.logger)
        self.last_sig = ""
        self.last_summary = ""
        self.last_use_fallback = False
        self.tray: Any = None

    def get_icon_path(self) -> str:
        for cand in (
            self.base_dir / "assets" / "wallshift-logo.png",
            Path("/usr/share/wallshift/assets/wallshift-logo.png"),
            Path("/usr/share/icons/hicolor/256x256/apps/wallshift-settings.png"),
            REPO_ROOT / "assets" / "wallshift-logo.png",
            self.base_dir / "Photos" / "wallshift-logo.png",
        ):
            if cand.is_file():
                return str(cand)
        return ""

    def _tray_state(self) -> dict[str, Any]:
        cfg = load_config(self.config_path, self.logger)
        mons = get_monitors(self.backend)
        net = check_network_state()
        use_fb, _rsn, assigned, fb_static = resolve_assignments(cfg, self.base_dir, mons, net)
        presets: list[tuple[str, str]] = []
        for p in cfg.get("MainWallpaperPresets", []):
            if isinstance(p, dict) and p.get("Label") and p.get("Wallpaper"):
                presets.append((str(p["Label"]), resolve_asset_path(self.base_dir, str(p["Wallpaper"]))))
        mon_lines = [
            (
                f"{m.short_id} ({m.phys_width}x{m.phys_height}) = {Path(assigned.get(m.connector, fb_static)).name}",
                m.short_id,
            )
            for m in mons
        ]
        return {
            "use_fallback": use_fb,
            "force_fallback": bool(cfg.get("ForceFallbackWallpaper", False)),
            "paused": bool(cfg.get("PauseAutoSwitching", False)),
            "icons_hidden": not are_desktop_icons_visible(),
            "icons_supported": _detect_icon_schema() is not None,
            "monitors": mon_lines,
            "presets": presets,
            "photos_dir": str(self.base_dir / "Photos"),
            "current_main": resolve_asset_path(self.base_dir, str(cfg.get("MainWallpaper", ""))),
        }

    def _detected_monitor_entries(self) -> list[tuple[str, str]]:
        mons = get_monitors(self.backend)
        entries: list[tuple[str, str]] = []
        seen: set[str] = set()
        for m in mons:
            if m.short_id and m.short_id not in seen:
                seen.add(m.short_id)
                prim = ", Primary" if m.is_primary else ""
                entries.append((m.short_id, f"{m.short_id} ({m.phys_width}x{m.phys_height}{prim})"))
        return entries

    def open_settings(self, standalone: bool = False) -> None:
        sys.path.insert(0, str(SCRIPT_DIR))
        from settings_ui import open_settings_dialog
        cfg = load_config(self.config_path, self.logger)
        detected = self._detected_monitor_entries()

        def _on_save(updated: dict[str, Any]) -> None:
            save_config(self.config_path, updated)
            self.logger.write("Settings saved from UI.")
            self.apply(reason="Settings UI saved", force=True, daemon_mode=not standalone)
            if self.tray is not None:
                self.tray.rebuild_menu()

        open_settings_dialog(
            base_dir=self.base_dir,
            current_cfg=cfg,
            detected_monitors=detected,
            icon_path=self.get_icon_path(),
            on_save=None if standalone else _on_save,
            on_identify=lambda: show_identify_overlays(get_monitors(self.backend), use_main_loop=False),
        )

    def apply(self, reason: str = "Manual", force: bool = False, daemon_mode: bool = False) -> dict[str, Any]:
        t0 = time.monotonic()
        cfg = load_config(self.config_path, self.logger)
        self.logger.max_bytes = int(cfg.get("LogMaxBytes", DEFAULT_LOG_MAX_BYTES) or DEFAULT_LOG_MAX_BYTES)

        if not force and bool(cfg.get("PauseAutoSwitching", False)):
            return {"applied": False, "summary": "Paused", "use_fallback": False}

        monitors = get_monitors(self.backend)
        network = check_network_state()
        use_fb, fb_reason, raw_assignments, fb_static = resolve_assignments(cfg, self.base_dir, monitors, network)
        anim_backdrop = find_animated_backdrop(self.base_dir, fb_static)

        # Split static vs animated targets
        static_assignments: dict[str, str] = {}
        active_animated: dict[str, str] = {}
        for m in monitors:
            target = raw_assignments.get(m.connector, fb_static)
            if not use_fb and is_animated(target):
                if daemon_mode and self.animated.set_video(m.connector, target):
                    active_animated[m.connector] = target
                static_assignments[m.connector] = anim_backdrop
            else:
                self.animated.stop(m.connector)
                static_assignments[m.connector] = target

        for conn in list(self.animated.procs.keys()):
            if conn not in active_animated:
                self.animated.stop(conn)

        sig = (
            f"FB|{fb_static}|{fb_reason}"
            if use_fb
            else "N|" + ";".join(f"{m.connector}={raw_assignments.get(m.connector, '')}" for m in sorted(monitors, key=lambda x: x.connector))
        )
        summary = (
            f"ALL={Path(fb_static).name}"
            if use_fb
            else ", ".join(f"{m.short_id}={Path(raw_assignments.get(m.connector, fb_static)).name}" for m in monitors)
        )

        if not force and sig == self.last_sig:
            return {"applied": False, "summary": summary, "use_fallback": use_fb}

        if self.backend == "gnome":
            _apply_gnome(monitors, static_assignments, fb_static, self.base_dir)
        elif self.backend == "sway":
            _apply_sway(monitors, static_assignments)
        elif self.backend == "hyprland":
            _apply_hyprland(monitors, static_assignments)
        elif self.backend == "kde":
            _apply_kde(monitors, static_assignments)
        else:
            _apply_x11(monitors, static_assignments)

        ms = int((time.monotonic() - t0) * 1000)
        mode = "Fallback" if use_fb else "Normal"
        detail = f"ALL -> {Path(fb_static).name} ({fb_reason})" if use_fb else summary.replace("=", " -> ")
        self.logger.write(f"{reason} | {mode} | {self.backend} | {detail} | net: {network['summary']} | {ms} ms")

        self.last_sig = sig
        self.last_summary = summary
        self.last_use_fallback = use_fb
        if self.tray is not None:
            try:
                self.tray.rebuild_menu()
            except Exception:
                pass
        return {"applied": True, "summary": summary, "use_fallback": use_fb, "elapsed_ms": ms}

    def run_daemon(self) -> int:
        from gi.repository import Gio, GLib

        cfg = load_config(self.config_path, self.logger)
        debounce_ms = max(0, int(cfg.get("DebounceMs", 150) or 150))
        loop = GLib.MainLoop()
        pending_id: list[int | None] = [None]
        pending_reason: list[str] = ["Startup"]

        def schedule(reason: str) -> None:
            pending_reason[0] = reason
            if pending_id[0] is not None:
                GLib.source_remove(pending_id[0])

            def _fire() -> bool:
                pending_id[0] = None
                try:
                    self.apply(reason=pending_reason[0], daemon_mode=True)
                except Exception as exc:
                    self.logger.write(f"ERROR ({pending_reason[0]}): {exc}")
                return False

            pending_id[0] = GLib.timeout_add(max(1, debounce_ms), _fire)

        # Subscribe to GNOME Mutter display changes (event-driven, zero polling)
        subs: list[tuple[Any, int]] = []
        try:
            sess = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            if self.backend == "gnome":
                sid = sess.signal_subscribe(
                    "org.gnome.Mutter.DisplayConfig",
                    "org.gnome.Mutter.DisplayConfig",
                    "MonitorsChanged",
                    "/org/gnome/Mutter/DisplayConfig",
                    None,
                    Gio.DBusSignalFlags.NONE,
                    lambda *_a: schedule("Display changed"),
                )
                subs.append((sess, sid))
        except Exception as exc:
            self.logger.write(f"WARNING: Session D-Bus watch unavailable: {exc}")

        # Subscribe to NetworkManager state changes
        try:
            sysbus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
            nid = sysbus.signal_subscribe(
                "org.freedesktop.NetworkManager",
                "org.freedesktop.NetworkManager",
                "StateChanged",
                "/org/freedesktop/NetworkManager",
                None,
                Gio.DBusSignalFlags.NONE,
                lambda *_a: schedule("Network changed"),
            )
            subs.append((sysbus, nid))
        except Exception as exc:
            self.logger.write(f"WARNING: NetworkManager D-Bus watch unavailable: {exc}")

        # Watch wallshift-config.json for live edits
        file_monitor = None
        try:
            gfile = Gio.File.new_for_path(str(self.config_path))
            file_monitor = gfile.monitor_file(Gio.FileMonitorFlags.NONE, None)
            file_monitor.connect("changed", lambda *_a: schedule("Config changed"))
        except Exception as exc:
            self.logger.write(f"WARNING: Config file watch unavailable: {exc}")

        # Watch Photos/ directory so new wallpapers appear in the tray menu immediately
        photos_monitor = None
        photos_pending: list[int | None] = [None]

        def schedule_tray_refresh(*_a: Any) -> None:
            if self.tray is None:
                return
            if photos_pending[0] is not None:
                GLib.source_remove(photos_pending[0])

            def _rebuild() -> bool:
                photos_pending[0] = None
                if self.tray is not None:
                    try:
                        self.tray.rebuild_menu()
                    except Exception:
                        pass
                return False

            photos_pending[0] = GLib.timeout_add(300, _rebuild)

        try:
            photos_dir = self.base_dir / "Photos"
            photos_dir.mkdir(parents=True, exist_ok=True)
            gp = Gio.File.new_for_path(str(photos_dir))
            photos_monitor = gp.monitor_directory(Gio.FileMonitorFlags.NONE, None)
            photos_monitor.connect("changed", schedule_tray_refresh)
        except Exception as exc:
            self.logger.write(f"WARNING: Photos folder watch unavailable: {exc}")

        use_gtk = False

        def _stop(*_a: Any) -> None:
            self.animated.stop_all()
            if use_gtk:
                try:
                    from gi.repository import Gtk
                    if Gtk.main_level() > 0:
                        Gtk.main_quit()
                        return
                except Exception:
                    pass
            loop.quit()

        signal.signal(signal.SIGTERM, _stop)
        signal.signal(signal.SIGINT, _stop)

        # Periodic lightweight fullscreen check for mpvpaper (no-op when no videos are playing)
        def _fs_tick() -> bool:
            if self.animated.procs:
                cur_cfg = load_config(self.config_path, self.logger)
                self.animated.update_fullscreen_pause(
                    self.backend, bool(cur_cfg.get("PauseAnimatedOnFullscreen", True))
                )
            return True

        fs_timer_id = GLib.timeout_add(1500, _fs_tick)

        self.logger.write(f"WallShift Linux daemon started (backend={self.backend}, debounce={debounce_ms} ms).")
        self.apply(reason="Startup", force=True, daemon_mode=True)

        # Optional top-bar system tray icon (AyatanaAppIndicator3 / AppIndicator3)
        if bool(cfg.get("ShowTrayIcon", True)) and (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
            try:
                sys.path.insert(0, str(SCRIPT_DIR))
                from tray import WallShiftTray

                def _toggle_fb() -> None:
                    c = load_config(self.config_path, self.logger)
                    c["ForceFallbackWallpaper"] = not bool(c.get("ForceFallbackWallpaper", False))
                    save_config(self.config_path, c)
                    self.apply(reason="Tray fallback toggled", force=True, daemon_mode=True)

                def _toggle_pause() -> None:
                    c = load_config(self.config_path, self.logger)
                    c["PauseAutoSwitching"] = not bool(c.get("PauseAutoSwitching", False))
                    save_config(self.config_path, c)
                    if not c["PauseAutoSwitching"]:
                        self.apply(reason="Auto-switching resumed", force=True, daemon_mode=True)
                    elif self.tray is not None:
                        self.tray.rebuild_menu()

                def _toggle_icons() -> None:
                    if toggle_desktop_icons():
                        hidden = not are_desktop_icons_visible()
                        self.logger.write(f"Desktop icons {'hidden' if hidden else 'shown'} from tray menu.")
                    if self.tray is not None:
                        self.tray.rebuild_menu()

                def _set_main(path_str: str) -> None:
                    if not os.path.isfile(path_str):
                        return
                    try:
                        saved = str(Path(path_str).resolve().relative_to(self.base_dir.resolve()))
                    except Exception:
                        saved = path_str
                    c = load_config(self.config_path, self.logger)
                    c["MainWallpaper"] = saved
                    save_config(self.config_path, c)
                    self.logger.write(f"Main monitor wallpaper set from tray menu: {saved}")
                    self.apply(reason="Main wallpaper changed from tray", force=True, daemon_mode=True)

                self.tray = WallShiftTray(
                    icon_path=self.get_icon_path(),
                    get_state=self._tray_state,
                    on_open_settings=lambda: self.open_settings(standalone=False),
                    on_refresh=lambda: self.apply(reason="Manual tray refresh", force=True, daemon_mode=True),
                    on_toggle_fallback=_toggle_fb,
                    on_toggle_pause=_toggle_pause,
                    on_toggle_icons=_toggle_icons,
                    on_identify=lambda: show_identify_overlays(get_monitors(self.backend), use_main_loop=False),
                    on_select_main=_set_main,
                    on_quit=_stop,
                )
                if self.tray.available:
                    use_gtk = True
                    self.logger.write("Top-bar tray icon active.")
                else:
                    self.tray = None
                    self.logger.write("NOTE: Install gir1.2-ayatanaappindicator3-0.1 for top-bar tray icon.")
            except Exception as exc:
                self.tray = None
                self.logger.write(f"NOTE: Tray icon unavailable ({exc}).")

        try:
            if use_gtk:
                from gi.repository import Gtk
                Gtk.main()
            else:
                loop.run()
        finally:
            self.animated.stop_all()
            for bus, sid in subs:
                try:
                    bus.signal_unsubscribe(sid)
                except Exception:
                    pass
            _ = file_monitor
            _ = photos_monitor
            _ = fs_timer_id
            self.logger.write("WallShift Linux daemon stopped.")
        return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="WallShift for Linux")
    parser.add_argument("--config", type=str, default="", help="Path to wallshift-config.json")
    parser.add_argument("--settings", action="store_true", help="Open dark GTK Settings UI")
    parser.add_argument("--apply-once", action="store_true", help="Apply wallpapers once and exit")
    parser.add_argument("--force", action="store_true", help="Force re-apply even if unchanged")
    parser.add_argument("--reason", type=str, default="Manual", help="Reason label for log entry")
    parser.add_argument("--list-monitors", action="store_true", help="List detected monitors")
    parser.add_argument("--identify", action="store_true", help="Briefly show monitor IDs on each screen")
    parser.add_argument("--toggle-icons", action="store_true", help="Toggle desktop icons (where supported)")
    parser.add_argument("--status", action="store_true", help="Print resolved status JSON")
    parser.add_argument("--toggle-fallback", action="store_true", help="Toggle ForceFallbackWallpaper")
    parser.add_argument("--toggle-pause", action="store_true", help="Toggle PauseAutoSwitching")
    parser.add_argument("--console", action="store_true", help="Mirror logs to stdout")
    args = parser.parse_args()

    default_base = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "wallshift"
    is_system_install = str(SCRIPT_DIR).startswith("/usr/")
    if is_system_install:
        base_dir = default_base
        (base_dir / "Photos").mkdir(parents=True, exist_ok=True)
    else:
        base_dir = default_base if (default_base / "wallshift-config.json").exists() else SCRIPT_DIR
    config_path = Path(args.config).expanduser().resolve() if args.config else (base_dir / "wallshift-config.json")
    if is_system_install and not config_path.exists():
        example = Path("/usr/share/wallshift/wallshift-config.example.json")
        if example.is_file():
            try:
                data = json.loads(example.read_text(encoding="utf-8"))
                data.setdefault("Wallpaper", {})["FallbackWallpaper"] = ""
                config_path.parent.mkdir(parents=True, exist_ok=True)
                config_path.write_text(json.dumps(data, indent=4) + "\n", encoding="utf-8")
            except Exception:
                pass

    ws = WallShiftLinux(base_dir=base_dir, config_path=config_path, console=args.console or args.apply_once)

    if args.list_monitors:
        mons = get_monitors(ws.backend)
        print(f"Backend: {ws.backend} ({len(mons)} monitor(s))")
        for m in mons:
            tag = " [PRIMARY]" if m.is_primary else ""
            print(f"  {m.connector:<12} ShortId={m.short_id:<14} {m.phys_width}x{m.phys_height} @{m.scale:g}x ({m.x},{m.y}){tag}")
        return 0

    if args.toggle_fallback:
        cfg = load_config(config_path, ws.logger)
        cfg["ForceFallbackWallpaper"] = not bool(cfg.get("ForceFallbackWallpaper", False))
        save_config(config_path, cfg)
        res = ws.apply(reason="Toggle fallback", force=True)
        print(json.dumps({"ForceFallbackWallpaper": cfg["ForceFallbackWallpaper"], **res}))
        return 0

    if args.toggle_pause:
        cfg = load_config(config_path, ws.logger)
        cfg["PauseAutoSwitching"] = not bool(cfg.get("PauseAutoSwitching", False))
        save_config(config_path, cfg)
        print(json.dumps({"PauseAutoSwitching": cfg["PauseAutoSwitching"]}))
        return 0

    if args.status:
        cfg = load_config(config_path, ws.logger)
        mons = get_monitors(ws.backend)
        net = check_network_state()
        use_fb, fb_reason, assigned, _fb = resolve_assignments(cfg, base_dir, mons, net)
        print(json.dumps({
            "backend": ws.backend,
            "use_fallback": use_fb,
            "fallback_reason": fb_reason,
            "network": net,
            "monitors": [dataclasses.asdict(m) for m in mons],
            "assignments": assigned,
        }, indent=2))
        return 0

    if args.identify:
        show_identify_overlays(get_monitors(ws.backend), use_main_loop=True)
        return 0

    if args.toggle_icons:
        ok = toggle_desktop_icons()
        print(json.dumps({"supported": ok, "hidden": not are_desktop_icons_visible()}))
        return 0 if ok else 1

    if args.settings:
        sys.path.insert(0, str(SCRIPT_DIR))
        from settings_ui import open_settings_dialog
        cfg = load_config(config_path, ws.logger)
        detected = ws._detected_monitor_entries()
        updated = open_settings_dialog(
            base_dir=base_dir,
            current_cfg=cfg,
            detected_monitors=detected,
            icon_path=ws.get_icon_path(),
            on_save=None,
            on_identify=lambda: show_identify_overlays(get_monitors(ws.backend), use_main_loop=False),
        )
        if updated is not None:
            save_config(config_path, updated)
            ws.apply(reason="Settings UI saved", force=True, daemon_mode=False)
        return 0

    if args.apply_once:
        ws.apply(reason=args.reason, force=args.force, daemon_mode=False)
        return 0

    return ws.run_daemon()


if __name__ == "__main__":
    sys.exit(main())
