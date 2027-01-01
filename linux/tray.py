#!/usr/bin/env python3
"""
Top-bar system tray indicator for WallShift Linux (GNOME / KDE / XFCE / Sway).
Uses AyatanaAppIndicator3 (preferred on Ubuntu) or AppIndicator3.
"""

from __future__ import annotations

import os
from pathlib import Path
from typing import Any, Callable

IMAGE_AND_VIDEO_EXTS = {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif", ".mp4", ".mov", ".wmv", ".m4v"}


def _load_indicator_modules() -> tuple[Any, Any] | tuple[None, None]:
    import gi
    try:
        gi.require_version("Gtk", "3.0")
        gi.require_version("Gdk", "3.0")
        from gi.repository import Gtk
    except Exception:
        return None, None
    for ns in ("AyatanaAppIndicator3", "AppIndicator3"):
        try:
            gi.require_version(ns, "0.1")
            mod = __import__(f"gi.repository.{ns}", fromlist=[ns])
            return Gtk, mod
        except Exception:
            continue
    return None, None


class WallShiftTray:
    def __init__(
        self,
        icon_path: str,
        get_state: Callable[[], dict[str, Any]],
        on_open_settings: Callable[[], None],
        on_refresh: Callable[[], None],
        on_toggle_fallback: Callable[[], None],
        on_toggle_pause: Callable[[], None],
        on_toggle_icons: Callable[[], None],
        on_identify: Callable[[], None],
        on_select_main: Callable[[str], None],
        on_quit: Callable[[], None],
        on_select_profile: Callable[[str], None] | None = None,
        on_check_updates: Callable[[], None] | None = None,
    ):
        self.Gtk, self.AI = _load_indicator_modules()
        self.available = self.Gtk is not None and self.AI is not None
        self.indicator = None
        if not self.available:
            return

        self.get_state = get_state
        self.on_open_settings = on_open_settings
        self.on_refresh = on_refresh
        self.on_toggle_fallback = on_toggle_fallback
        self.on_toggle_pause = on_toggle_pause
        self.on_toggle_icons = on_toggle_icons
        self.on_identify = on_identify
        self.on_select_main = on_select_main
        self.on_select_profile = on_select_profile
        self.on_check_updates = on_check_updates
        self.on_quit = on_quit

        icon_name = "preferences-desktop-wallpaper"
        self.indicator = self.AI.Indicator.new(
            "wallshift-linux",
            icon_name,
            self.AI.IndicatorCategory.APPLICATION_STATUS,
        )
        if icon_path and os.path.isfile(icon_path):
            p = Path(icon_path).resolve()
            self.indicator.set_icon_theme_path(str(p.parent))
            self.indicator.set_icon_full(p.stem, "WallShift")
        self.indicator.set_status(self.AI.IndicatorStatus.ACTIVE)
        self.indicator.set_title("WallShift")
        self.rebuild_menu()

    def rebuild_menu(self) -> None:
        if not self.available or self.indicator is None:
            return
        Gtk = self.Gtk
        state = self.get_state()
        menu = Gtk.Menu()

        mode = "Fallback (manual)" if state.get("force_fallback") else ("Fallback (auto)" if state.get("use_fallback") else "Normal")
        status_item = Gtk.MenuItem(label=f"Status: {mode}")
        status_item.set_sensitive(False)
        menu.append(status_item)

        monitors = state.get("monitors", [])
        mon_root = Gtk.MenuItem(label=f"Monitors ({len(monitors)})")
        mon_sub = Gtk.Menu()
        if not monitors:
            empty = Gtk.MenuItem(label="No active monitors")
            empty.set_sensitive(False)
            mon_sub.append(empty)
        else:
            def _copy_id(short_id: str) -> None:
                try:
                    from gi.repository import Gdk
                    cb = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
                    cb.set_text(short_id, -1)
                    cb.store()
                except Exception:
                    pass

            for row in monitors:
                label_text, copy_id = row if isinstance(row, (tuple, list)) else (str(row), str(row).split("=")[0].strip())
                mi = Gtk.MenuItem(label=label_text)
                mi.connect("activate", lambda _w, sid=copy_id: _copy_id(sid))
                mon_sub.append(mi)
            mon_sub.append(Gtk.SeparatorMenuItem())
            id_item = Gtk.MenuItem(label="Identify monitors")
            id_item.connect("activate", lambda *_a: self.on_identify())
            mon_sub.append(id_item)
        mon_root.set_submenu(mon_sub)
        menu.append(mon_root)

        menu.append(Gtk.SeparatorMenuItem())

        settings_item = Gtk.MenuItem(label="Settings...")
        settings_item.connect("activate", lambda *_a: self.on_open_settings())
        menu.append(settings_item)

        refresh_item = Gtk.MenuItem(label="Refresh wallpapers now")
        refresh_item.connect("activate", lambda *_a: self.on_refresh())
        menu.append(refresh_item)

        fb_item = Gtk.CheckMenuItem(label="Force fallback wallpaper")
        fb_item.set_active(bool(state.get("force_fallback")))
        fb_item.connect("activate", lambda *_a: self.on_toggle_fallback())
        menu.append(fb_item)

        pause_item = Gtk.CheckMenuItem(label="Pause auto-switching")
        pause_item.set_active(bool(state.get("paused")))
        pause_item.connect("activate", lambda *_a: self.on_toggle_pause())
        menu.append(pause_item)

        if state.get("icons_supported"):
            icons_item = Gtk.CheckMenuItem(label="Hide desktop icons")
            icons_item.set_active(bool(state.get("icons_hidden")))
            icons_item.connect("activate", lambda *_a: self.on_toggle_icons())
            menu.append(icons_item)

        main_root = Gtk.MenuItem(label="Main monitor wallpaper")
        main_sub = Gtk.Menu()
        presets: list[tuple[str, str]] = state.get("presets", [])
        cur_main = state.get("current_main", "")
        if not presets:
            photos_dir = Path(state.get("photos_dir", ""))
            if photos_dir.is_dir():
                for f in sorted(photos_dir.iterdir(), key=lambda x: x.name.lower()):
                    if f.is_file() and f.suffix.lower() in IMAGE_AND_VIDEO_EXTS:
                        presets.append((f.stem, str(f.resolve())))
        if not presets:
            empty_p = Gtk.MenuItem(label="No wallpapers in Photos/ yet")
            empty_p.set_sensitive(False)
            main_sub.append(empty_p)
        else:
            for lbl, full_path in presets:
                item = Gtk.CheckMenuItem(label=lbl)
                exists = bool(full_path) and os.path.isfile(full_path)
                item.set_sensitive(exists)
                if exists and cur_main:
                    try:
                        item.set_active(Path(full_path).resolve() == Path(cur_main).resolve())
                    except Exception:
                        pass
                item.connect("activate", lambda _w, p=full_path: self.on_select_main(p))
                main_sub.append(item)
        main_root.set_submenu(main_sub)
        menu.append(main_root)

        profiles: list[str] = state.get("profiles", [])
        if profiles and self.on_select_profile is not None:
            prof_root = Gtk.MenuItem(label="Profiles")
            prof_sub = Gtk.Menu()
            for pname in profiles:
                pitem = Gtk.MenuItem(label=pname)
                pitem.connect("activate", lambda _w, nm=pname: self.on_select_profile(nm))
                prof_sub.append(pitem)
            prof_root.set_submenu(prof_sub)
            menu.append(prof_root)

        menu.append(Gtk.SeparatorMenuItem())

        def _open_releases(*_a: Any) -> None:
            if self.on_check_updates is not None:
                self.on_check_updates()
                return
            import subprocess
            subprocess.Popen(
                ["xdg-open", "https://github.com/Maskuh/WallShift/releases"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )

        updates_item = Gtk.MenuItem(label="Check for updates...")
        updates_item.connect("activate", _open_releases)
        menu.append(updates_item)

        exit_item = Gtk.MenuItem(label="Exit WallShift")
        exit_item.connect("activate", lambda *_a: self.on_quit())
        menu.append(exit_item)

        menu.show_all()
        self.indicator.set_menu(menu)
