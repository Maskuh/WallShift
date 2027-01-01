#!/usr/bin/env python3
"""
Dark 4-tab GTK3 Settings UI for WallShift Linux.
Mirrors the Windows WallShift Settings window (Displays, Presets & Resolutions, Fallback & General, Network).
"""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from typing import Any, Callable
from urllib.parse import unquote, urlparse

DARK_CSS = b"""
window, dialog {
    background-color: #111319;
    color: #f1f5f9;
    font-family: "Segoe UI", "Ubuntu", "Sans";
    font-size: 13px;
}
.header-title {
    font-size: 20px;
    font-weight: 700;
    color: #f8fafc;
}
.header-sub, .muted {
    color: #94a3b8;
    font-size: 12px;
}
.status-ok {
    color: #34d399;
    font-size: 12px;
    font-weight: 600;
}
.status-fb {
    color: #fbbf24;
    font-size: 12px;
    font-weight: 600;
}
notebook > header {
    background-color: #111319;
    border: none;
}
notebook > header > tabs > tab {
    background-color: #111319;
    color: #94a3b8;
    padding: 9px 18px;
    border: 1px solid transparent;
    border-bottom: none;
    border-top-left-radius: 8px;
    border-top-right-radius: 8px;
}
notebook > header > tabs > tab:checked {
    background-color: #191c25;
    color: #f8fafc;
    font-weight: 600;
    border-color: #363d4e;
    box-shadow: inset 0 2px 0 #6366f1;
}
notebook > stack {
    background-color: #191c25;
    border: 1px solid #363d4e;
    border-radius: 8px;
}
entry, combobox button, spinbutton, treeview.view {
    background-color: #232733;
    color: #f1f5f9;
    border: 1px solid #363d4e;
    border-radius: 6px;
}
entry:focus, combobox button:focus, spinbutton:focus {
    border-color: #6366f1;
}
treeview.view:selected {
    background-color: #4338ca;
    color: #f8fafc;
}
treeview.view header button {
    background-color: #1e222d;
    color: #94a3b8;
    font-weight: 600;
    border-color: #363d4e;
}
button {
    background-color: #232733;
    color: #f1f5f9;
    border: 1px solid #363d4e;
    border-radius: 6px;
    padding: 6px 13px;
}
button:hover {
    background-color: #2f3544;
    border-color: #4e5870;
}
button.primary {
    background-color: #6366f1;
    color: #ffffff;
    border: none;
    font-weight: 600;
}
button.primary:hover {
    background-color: #787bf8;
}
checkbutton label {
    color: #f1f5f9;
}
.preview-box {
    background-color: #0d0f15;
    border: 1px solid #363d4e;
    border-radius: 7px;
}
separator {
    background-color: #2a2f3d;
}
"""


def _list_system_backgrounds() -> list[str]:
    exts = {".jpg", ".jpeg", ".png", ".bmp", ".webp"}
    out: list[str] = []
    bg_root = Path("/usr/share/backgrounds")
    if bg_root.is_dir():
        for p in sorted(bg_root.rglob("*")):
            if p.is_file() and p.suffix.lower() in exts:
                out.append(str(p))
    return out


def _to_relative(base_dir: Path, chosen: str) -> str:
    if not chosen:
        return ""
    try:
        full = Path(chosen).resolve()
        root = base_dir.resolve()
        rel = full.relative_to(root)
        return str(rel)
    except Exception:
        return chosen


def _resolve_display_path(base_dir: Path, val: str) -> str:
    if not val or not val.strip():
        return ""
    p = Path(os.path.expanduser(val.strip().replace("\\", os.sep)))
    return str(p if p.is_absolute() else (base_dir / p).resolve())


def open_settings_dialog(
    base_dir: Path,
    current_cfg: dict[str, Any],
    detected_monitors: list[Any],
    icon_path: str = "",
    config_path: Path | None = None,
    status_text: str = "",
    status_fallback: bool = False,
    on_save: Callable[[dict[str, Any]], None] | None = None,
    on_identify: Callable[[], None] | None = None,
    on_imported: Callable[[str], None] | None = None,
    on_list_networks: Callable[[], list[tuple[str, str, str]]] | None = None,
) -> dict[str, Any] | None:
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    gi.require_version("GdkPixbuf", "2.0")
    from gi.repository import Gdk, GdkPixbuf, GLib, Gtk

    # Give Settings a dedicated Wayland/X11 app_id matching wallshift-settings.desktop
    # so GNOME shows the WallShift icon in the dock instead of a generic Python gear.
    GLib.set_prgname("wallshift-settings")
    GLib.set_application_name("WallShift Settings")
    Gtk.Window.set_default_icon_name("wallshift-settings")

    provider = Gtk.CssProvider()
    provider.load_from_data(DARK_CSS)
    Gtk.StyleContext.add_provider_for_screen(
        Gdk.Screen.get_default(), provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
    )

    win = Gtk.Window(title="WallShift Settings")
    win.set_default_size(700, 620)
    win.set_position(Gtk.WindowPosition.CENTER)
    if icon_path and os.path.isfile(icon_path):
        try:
            win.set_icon_from_file(icon_path)
        except Exception:
            pass

    result_box: list[dict[str, Any] | None] = [None]

    def browse_media(initial: str = "") -> str | None:
        dlg = Gtk.FileChooserDialog(
            title="Select Wallpaper Image or Video",
            parent=win,
            action=Gtk.FileChooserAction.OPEN,
        )
        dlg.add_buttons(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_OPEN, Gtk.ResponseType.OK)
        flt = Gtk.FileFilter()
        flt.set_name("Wallpapers & Videos")
        for pat in ("*.png", "*.jpg", "*.jpeg", "*.bmp", "*.webp", "*.gif", "*.mp4", "*.mov", "*.wmv", "*.m4v"):
            flt.add_pattern(pat)
            flt.add_pattern(pat.upper())
        dlg.add_filter(flt)
        flt_all = Gtk.FileFilter()
        flt_all.set_name("All files")
        flt_all.add_pattern("*")
        dlg.add_filter(flt_all)

        photos_dir = base_dir / "Photos"
        if initial and os.path.exists(initial):
            dlg.set_current_folder(str(Path(initial).parent))
        elif photos_dir.is_dir():
            dlg.set_current_folder(str(photos_dir))
        elif os.path.isdir("/usr/share/backgrounds"):
            dlg.set_current_folder("/usr/share/backgrounds")

        chosen = None
        if dlg.run() == Gtk.ResponseType.OK:
            chosen = dlg.get_filename()
        dlg.destroy()
        return chosen

    def make_label(text: str, css_class: str = "", bold: bool = False) -> Gtk.Label:
        lbl = Gtk.Label()
        lbl.set_xalign(0.0)
        if bold:
            lbl.set_markup(f"<b>{text}</b>")
        else:
            lbl.set_text(text)
        if css_class:
            lbl.get_style_context().add_class(css_class)
        return lbl

    # Normalize monitor entries to (raw_short_id, rich_label)
    mon_entries: list[tuple[str, str]] = []
    mon_raw_ids: list[str] = []
    for entry in detected_monitors:
        if isinstance(entry, (tuple, list)) and len(entry) >= 2:
            raw_id, label_txt = str(entry[0]), str(entry[1])
        else:
            raw_id, label_txt = str(entry), str(entry)
        if raw_id and raw_id not in mon_raw_ids:
            mon_raw_ids.append(raw_id)
            mon_entries.append((raw_id, label_txt))

    def _raw_id_from_label(lbl: str) -> str:
        t = (lbl or "").strip()
        for rid, ltxt in mon_entries:
            if t == ltxt or t == rid:
                return rid
        return t.split(" (", 1)[0].strip()

    def make_thumb_preview(w: int = 96, h: int = 54) -> tuple[Gtk.Box, Gtk.Image]:
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        box.get_style_context().add_class("preview-box")
        box.set_size_request(w, h)
        im = Gtk.Image()
        box.pack_start(im, True, True, 0)
        return box, im

    def _find_placeholder() -> str:
        for cand in (
            base_dir / "assets" / "animated-placeholder.png",
            Path("/usr/share/wallshift/assets/animated-placeholder.png"),
            Path(__file__).resolve().parent.parent / "assets" / "animated-placeholder.png",
        ):
            if cand.is_file():
                return str(cand)
        return ""

    def set_thumb(img_widget: Gtk.Image, raw_val: str, w: int = 92, h: int = 50) -> None:
        fp = _resolve_display_path(base_dir, raw_val)
        if fp and os.path.isfile(fp):
            if Path(fp).suffix.lower() in {".mp4", ".mov", ".wmv", ".m4v", ".gif"}:
                fp = _find_placeholder() or fp
            try:
                pb = GdkPixbuf.Pixbuf.new_from_file_at_scale(fp, w, h, True)
                img_widget.set_from_pixbuf(pb)
                return
            except Exception:
                pass
        img_widget.clear()

    def _extract_dropped_path(selection_data: Any) -> str:
        try:
            uris = selection_data.get_uris()
            if uris:
                parsed = urlparse(uris[0])
                if parsed.scheme == "file":
                    return unquote(parsed.path)
            raw = (selection_data.get_text() or "").strip()
            if raw:
                first = raw.splitlines()[0].strip()
                if first.startswith("file://"):
                    return unquote(urlparse(first).path)
                return first
        except Exception:
            pass
        return ""

    def attach_file_drop(widget: Gtk.Widget, on_path: Callable[[str], None]) -> None:
        targets = [Gtk.TargetEntry.new("text/uri-list", 0, 0)]
        widget.drag_dest_set(Gtk.DestDefaults.ALL, targets, Gdk.DragAction.COPY)

        def _on_drag_data(_w: Any, _ctx: Any, _x: int, _y: int, data: Any, _info: int, _t: int) -> None:
            dropped = _extract_dropped_path(data)
            if dropped and os.path.isfile(dropped):
                on_path(dropped)

        widget.connect("drag-data-received", _on_drag_data)

    def make_entry_browse(initial: str, with_thumb: bool = False) -> tuple[Gtk.Box, Gtk.Entry]:
        row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
        entry = Gtk.Entry()
        entry.set_text(initial)
        btn = Gtk.Button(label="Browse...")
        thumb_img = None
        if with_thumb:
            tbox, thumb_img = make_thumb_preview(84, 48)
            row.pack_start(tbox, False, False, 0)
            entry.connect("changed", lambda *_a: set_thumb(thumb_img, entry.get_text(), 80, 44))
            set_thumb(thumb_img, initial, 80, 44)
            attach_file_drop(tbox, lambda p: entry.set_text(_to_relative(base_dir, p)))

        attach_file_drop(entry, lambda p: entry.set_text(_to_relative(base_dir, p)))

        def _on_browse(*_a: Any) -> None:
            p = browse_media(_resolve_display_path(base_dir, entry.get_text()))
            if p:
                entry.set_text(_to_relative(base_dir, p))

        btn.connect("clicked", _on_browse)
        row.pack_start(entry, True, True, 0)
        row.pack_start(btn, False, False, 0)
        return row, entry

    outer = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
    outer.set_border_width(18)
    win.add(outer)

    outer.pack_start(make_label("WallShift Settings", "header-title"), False, False, 0)
    lbl_status = make_label(
        status_text if status_text else "Configure per-monitor wallpapers, presets, profiles, and fallback.",
        ("status-fb" if status_fallback else "status-ok") if status_text else "header-sub",
    )
    outer.pack_start(lbl_status, False, False, 0)

    notebook = Gtk.Notebook()
    outer.pack_start(notebook, True, True, 0)

    # ------------------------------------------------------------
    # TAB 1: DISPLAYS
    # ------------------------------------------------------------
    tab_displays = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
    tab_displays.set_border_width(16)
    notebook.append_page(tab_displays, Gtk.Label(label="Displays"))

    tab_displays.pack_start(make_label("Main monitor wallpaper:", bold=True), False, False, 0)
    row_main, ent_main = make_entry_browse(str(current_cfg.get("MainWallpaper", "")), with_thumb=True)
    tab_displays.pack_start(row_main, False, False, 0)

    tab_displays.pack_start(make_label("Secondary monitor wallpaper:", bold=True), False, False, 2)
    row_sec, ent_sec = make_entry_browse(str(current_cfg.get("SecondaryWallpaper", "")), with_thumb=True)
    tab_displays.pack_start(row_sec, False, False, 0)

    tab_displays.pack_start(make_label("Preferred primary monitor & fit mode:", bold=True), False, False, 2)
    pref_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    cmb_pref = Gtk.ComboBoxText()
    cmb_pref.append_text("(Auto)")
    for _rid, lbl_txt in mon_entries:
        cmb_pref.append_text(lbl_txt)
    cur_pref = str(current_cfg.get("PreferredPrimaryId", "") or "").strip()
    if cur_pref:
        if cur_pref not in mon_raw_ids:
            cmb_pref.append_text(cur_pref)
            cmb_pref.set_active(1 + len(mon_entries))
        else:
            cmb_pref.set_active(1 + mon_raw_ids.index(cur_pref))
    else:
        cmb_pref.set_active(0)
    cmb_pref.set_size_request(165, -1)
    pref_row.pack_start(cmb_pref, False, False, 0)

    fit_modes = ["Fill", "Fit", "Stretch", "Center", "Span"]
    cmb_fit = Gtk.ComboBoxText()
    for fm in fit_modes:
        cmb_fit.append_text(fm)
    cur_fit = str(current_cfg.get("FitMode", "Fill") or "Fill").strip()
    fit_idx = next((i for i, fm in enumerate(fit_modes) if fm.lower() == cur_fit.lower()), 0)
    cmb_fit.set_active(fit_idx)
    pref_row.pack_start(make_label("Fit:", "muted"), False, False, 0)
    pref_row.pack_start(cmb_fit, False, False, 0)

    if on_identify is not None:
        btn_identify = Gtk.Button(label="Identify Monitors")
        btn_identify.connect("clicked", lambda *_a: on_identify())
        pref_row.pack_start(btn_identify, False, False, 0)
    tab_displays.pack_start(pref_row, False, False, 0)

    tab_displays.pack_start(make_label("Per-monitor rules (TV / specific ShortId, optional fit override):", bold=True), False, False, 2)
    store_rules = Gtk.ListStore(str, str, str)
    for r in current_cfg.get("TvMonitorRules", []):
        if isinstance(r, dict) and r.get("ShortId"):
            rf = str(r.get("FitMode", "") or "").strip() or "Default"
            store_rules.append([str(r["ShortId"]), rf, str(r.get("Wallpaper", ""))])

    tv_rules = Gtk.TreeView(model=store_rules)
    tv_rules.append_column(Gtk.TreeViewColumn("Monitor ID", Gtk.CellRendererText(), text=0))
    tv_rules.append_column(Gtk.TreeViewColumn("Fit", Gtk.CellRendererText(), text=1))
    tv_rules.append_column(Gtk.TreeViewColumn("Wallpaper", Gtk.CellRendererText(), text=2))
    sw_rules = Gtk.ScrolledWindow()
    sw_rules.set_min_content_height(105)
    sw_rules.add(tv_rules)
    tab_displays.pack_start(sw_rules, True, True, 0)

    rule_edit = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
    cmb_rule_id = Gtk.ComboBoxText.new_with_entry()
    cmb_rule_id.set_size_request(100, -1)
    cmb_rule_id.get_child().set_width_chars(10)
    rule_ids_seen: set[str] = set()
    for _rid, lbl_txt in mon_entries:
        cmb_rule_id.append_text(lbl_txt)
        rule_ids_seen.add(_rid)
    for row in store_rules:
        if row[0] not in rule_ids_seen:
            cmb_rule_id.append_text(row[0])
            rule_ids_seen.add(row[0])
    cmb_rule_fit = Gtk.ComboBoxText()
    rule_fit_opts = ["Default", "Fill", "Fit", "Stretch", "Center"]
    for rf in rule_fit_opts:
        cmb_rule_fit.append_text(rf)
    cmb_rule_fit.set_active(0)
    ent_rule_wp = Gtk.Entry()
    ent_rule_wp.set_placeholder_text("Wallpaper path (or drop file)...")
    attach_file_drop(ent_rule_wp, lambda p: ent_rule_wp.set_text(_to_relative(base_dir, p)))
    btn_rule_br = Gtk.Button(label="...")
    btn_rule_add = Gtk.Button(label="Add")
    btn_rule_del = Gtk.Button(label="Remove")

    def _on_rule_id_changed(*_a: Any) -> None:
        sid = _raw_id_from_label(cmb_rule_id.get_active_text() or "")
        for row in store_rules:
            if row[0].lower() == sid.lower():
                fi = next((i for i, x in enumerate(rule_fit_opts) if x.lower() == row[1].lower()), 0)
                cmb_rule_fit.set_active(fi)
                ent_rule_wp.set_text(row[2])
                return

    def _upsert_rule() -> None:
        sid = _raw_id_from_label(cmb_rule_id.get_active_text() or "")
        wp = ent_rule_wp.get_text().strip()
        rf = cmb_rule_fit.get_active_text() or "Default"
        if not sid or not wp:
            return
        for row in store_rules:
            if row[0].lower() == sid.lower():
                row[1] = rf
                row[2] = wp
                cmb_rule_id.get_child().set_text("")
                cmb_rule_fit.set_active(0)
                ent_rule_wp.set_text("")
                return
        store_rules.append([sid, rf, wp])
        if sid not in rule_ids_seen:
            cmb_rule_id.append_text(sid)
            rule_ids_seen.add(sid)
        cmb_rule_id.get_child().set_text("")
        cmb_rule_fit.set_active(0)
        ent_rule_wp.set_text("")

    cmb_rule_id.connect("changed", _on_rule_id_changed)
    btn_rule_br.connect("clicked", lambda *_a: (p := browse_media(ent_rule_wp.get_text())) and ent_rule_wp.set_text(_to_relative(base_dir, p)))
    btn_rule_add.connect("clicked", lambda *_a: _upsert_rule())
    btn_rule_del.connect("clicked", lambda *_a: (sel := tv_rules.get_selection().get_selected())[1] and store_rules.remove(sel[1]))
    rule_edit.pack_start(cmb_rule_id, False, False, 0)
    rule_edit.pack_start(cmb_rule_fit, False, False, 0)
    rule_edit.pack_start(ent_rule_wp, True, True, 0)
    rule_edit.pack_start(btn_rule_br, False, False, 0)
    rule_edit.pack_start(btn_rule_add, False, False, 0)
    rule_edit.pack_start(btn_rule_del, False, False, 0)
    tab_displays.pack_start(rule_edit, False, False, 0)

    # ------------------------------------------------------------
    # TAB 2: PRESETS & RESOLUTIONS
    # ------------------------------------------------------------
    tab_presets = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
    tab_presets.set_border_width(16)
    notebook.append_page(tab_presets, Gtk.Label(label="Presets & Resolutions"))

    tab_presets.pack_start(make_label("Tray quick-switch presets (leave empty to auto-list Photos/):", bold=True), False, False, 0)
    store_pre = Gtk.ListStore(str, str)
    for p in current_cfg.get("MainWallpaperPresets", []):
        if isinstance(p, dict) and p.get("Label"):
            store_pre.append([str(p["Label"]), str(p.get("Wallpaper", ""))])
    tv_pre = Gtk.TreeView(model=store_pre)
    tv_pre.append_column(Gtk.TreeViewColumn("Label", Gtk.CellRendererText(), text=0))
    tv_pre.append_column(Gtk.TreeViewColumn("Wallpaper", Gtk.CellRendererText(), text=1))
    sw_pre = Gtk.ScrolledWindow()
    sw_pre.set_min_content_height(110)
    sw_pre.add(tv_pre)
    tab_presets.pack_start(sw_pre, True, True, 0)

    pre_edit = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
    ent_pre_lbl = Gtk.Entry()
    ent_pre_lbl.set_placeholder_text("Label")
    ent_pre_lbl.set_width_chars(12)
    ent_pre_wp = Gtk.Entry()
    ent_pre_wp.set_placeholder_text("Wallpaper path...")
    attach_file_drop(ent_pre_wp, lambda p: (ent_pre_wp.set_text(_to_relative(base_dir, p)), not ent_pre_lbl.get_text().strip() and ent_pre_lbl.set_text(Path(p).stem)))
    btn_pre_br = Gtk.Button(label="...")
    btn_pre_add = Gtk.Button(label="Add")
    btn_pre_del = Gtk.Button(label="Remove")

    def _on_pre_br(*_a: Any) -> None:
        p = browse_media(ent_pre_wp.get_text())
        if p:
            ent_pre_wp.set_text(_to_relative(base_dir, p))
            if not ent_pre_lbl.get_text().strip():
                ent_pre_lbl.set_text(Path(p).stem)

    def _add_pre(*_a: Any) -> None:
        lb = ent_pre_lbl.get_text().strip()
        wp = ent_pre_wp.get_text().strip()
        if lb and wp:
            store_pre.append([lb, wp])
            ent_pre_lbl.set_text("")
            ent_pre_wp.set_text("")

    btn_pre_br.connect("clicked", _on_pre_br)
    btn_pre_add.connect("clicked", _add_pre)
    btn_pre_del.connect("clicked", lambda *_a: (sel := tv_pre.get_selection().get_selected())[1] and store_pre.remove(sel[1]))
    pre_edit.pack_start(ent_pre_lbl, False, False, 0)
    pre_edit.pack_start(ent_pre_wp, True, True, 0)
    pre_edit.pack_start(btn_pre_br, False, False, 0)
    pre_edit.pack_start(btn_pre_add, False, False, 0)
    pre_edit.pack_start(btn_pre_del, False, False, 0)
    tab_presets.pack_start(pre_edit, False, False, 0)

    tab_presets.pack_start(make_label("Resolution rules (e.g. portrait/landscape displays):", bold=True), False, False, 4)
    store_res = Gtk.ListStore(str, str, str)
    for rr in current_cfg.get("ResolutionRules", []):
        if isinstance(rr, dict):
            store_res.append([str(rr.get("Width", "")), str(rr.get("Height", "")), str(rr.get("Wallpaper", ""))])
    tv_res = Gtk.TreeView(model=store_res)
    tv_res.append_column(Gtk.TreeViewColumn("Width", Gtk.CellRendererText(), text=0))
    tv_res.append_column(Gtk.TreeViewColumn("Height", Gtk.CellRendererText(), text=1))
    tv_res.append_column(Gtk.TreeViewColumn("Wallpaper", Gtk.CellRendererText(), text=2))
    sw_res = Gtk.ScrolledWindow()
    sw_res.set_min_content_height(110)
    sw_res.add(tv_res)
    tab_presets.pack_start(sw_res, True, True, 0)

    res_edit = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
    ent_rw = Gtk.Entry()
    ent_rw.set_text("1920")
    ent_rw.set_width_chars(6)
    ent_rh = Gtk.Entry()
    ent_rh.set_text("1080")
    ent_rh.set_width_chars(6)
    ent_rwp = Gtk.Entry()
    ent_rwp.set_placeholder_text("Wallpaper path...")
    attach_file_drop(ent_rwp, lambda p: ent_rwp.set_text(_to_relative(base_dir, p)))
    btn_rbr = Gtk.Button(label="...")
    btn_radd = Gtk.Button(label="Add")
    btn_rdel = Gtk.Button(label="Remove")

    def _add_res(*_a: Any) -> None:
        w, h, wp = ent_rw.get_text().strip(), ent_rh.get_text().strip(), ent_rwp.get_text().strip()
        if w.isdigit() and h.isdigit() and int(w) > 0 and int(h) > 0 and wp:
            store_res.append([w, h, wp])
            ent_rwp.set_text("")

    btn_rbr.connect("clicked", lambda *_a: (p := browse_media(ent_rwp.get_text())) and ent_rwp.set_text(_to_relative(base_dir, p)))
    btn_radd.connect("clicked", _add_res)
    btn_rdel.connect("clicked", lambda *_a: (sel := tv_res.get_selection().get_selected())[1] and store_res.remove(sel[1]))
    res_edit.pack_start(ent_rw, False, False, 0)
    res_edit.pack_start(make_label("x", "muted"), False, False, 0)
    res_edit.pack_start(ent_rh, False, False, 0)
    res_edit.pack_start(ent_rwp, True, True, 0)
    res_edit.pack_start(btn_rbr, False, False, 0)
    res_edit.pack_start(btn_radd, False, False, 0)
    res_edit.pack_start(btn_rdel, False, False, 0)
    tab_presets.pack_start(res_edit, False, False, 0)

    # ------------------------------------------------------------
    # TAB 3: FALLBACK & GENERAL
    # ------------------------------------------------------------
    tab_fb = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
    tab_fb.set_border_width(16)
    notebook.append_page(tab_fb, Gtk.Label(label="Fallback & General"))

    tab_fb.pack_start(make_label("Fallback wallpaper (system backgrounds or custom):", bold=True), False, False, 0)
    fb_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    cmb_fb = Gtk.ComboBoxText.new_with_entry()
    sys_bgs = _list_system_backgrounds()
    cur_fb = str(current_cfg.get("FallbackWallpaper", "") or "").strip()
    seen_fb: set[str] = set()
    for bg in sys_bgs:
        cmb_fb.append_text(bg)
        seen_fb.add(bg)
    if cur_fb and cur_fb not in seen_fb:
        cmb_fb.append_text(cur_fb)
    if cur_fb:
        cmb_fb.get_child().set_text(cur_fb)
    elif sys_bgs:
        cmb_fb.set_active(0)
    btn_fb_br = Gtk.Button(label="Browse...")
    btn_fb_br.connect("clicked", lambda *_a: (p := browse_media(cmb_fb.get_child().get_text())) and cmb_fb.get_child().set_text(p))
    attach_file_drop(cmb_fb.get_child(), lambda p: cmb_fb.get_child().set_text(p))
    fb_row.pack_start(cmb_fb, True, True, 0)
    fb_row.pack_start(btn_fb_br, False, False, 0)
    tab_fb.pack_start(fb_row, False, False, 0)

    mid_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=18)
    prev_frame = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
    prev_frame.get_style_context().add_class("preview-box")
    prev_frame.set_size_request(240, 135)
    img_prev = Gtk.Image()
    prev_frame.pack_start(img_prev, True, True, 0)
    attach_file_drop(prev_frame, lambda p: cmb_fb.get_child().set_text(p))
    mid_row.pack_start(prev_frame, False, False, 0)

    def _update_preview(*_a: Any) -> None:
        fp = _resolve_display_path(base_dir, cmb_fb.get_child().get_text())
        if fp and os.path.isfile(fp) and Path(fp).suffix.lower() not in {".mp4", ".mov", ".wmv", ".m4v"}:
            try:
                pb = GdkPixbuf.Pixbuf.new_from_file_at_scale(fp, 236, 131, True)
                img_prev.set_from_pixbuf(pb)
                return
            except Exception:
                pass
        img_prev.clear()

    cmb_fb.get_child().connect("changed", _update_preview)
    _update_preview()

    toggles = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
    chk_force_fb = Gtk.CheckButton(label="Force fallback wallpaper right now")
    chk_force_fb.set_active(bool(current_cfg.get("ForceFallbackWallpaper", False)))
    chk_pause = Gtk.CheckButton(label="Pause auto-switching")
    chk_pause.set_active(bool(current_cfg.get("PauseAutoSwitching", False)))
    chk_pause_fs = Gtk.CheckButton(label="Pause video wallpapers on fullscreen apps")
    chk_pause_fs.set_active(bool(current_cfg.get("PauseAnimatedOnFullscreen", True)))
    chk_batt = Gtk.CheckButton(label="Pause video wallpapers on battery power")
    chk_batt.set_active(bool(current_cfg.get("PauseAnimatedOnBattery", True)))
    chk_tray = Gtk.CheckButton(label="Show top-bar tray icon (restart service to apply)")
    chk_tray.set_active(bool(current_cfg.get("ShowTrayIcon", True)))
    for w in (chk_force_fb, chk_pause, chk_pause_fs, chk_batt, chk_tray):
        toggles.pack_start(w, False, False, 0)
    mid_row.pack_start(toggles, True, True, 0)
    tab_fb.pack_start(mid_row, False, False, 4)

    tab_fb.pack_start(Gtk.Separator(orientation=Gtk.Orientation.HORIZONTAL), False, False, 2)
    deb_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
    deb_row.pack_start(make_label("Event debounce (ms):", bold=True), False, False, 0)
    spin_deb = Gtk.SpinButton.new_with_range(0, 5000, 50)
    raw_deb = current_cfg.get("DebounceMs", 150)
    spin_deb.set_value(max(0, min(5000, 150 if raw_deb is None else int(raw_deb))))
    deb_row.pack_start(spin_deb, False, False, 0)
    deb_row.pack_start(make_label("Supports PNG, JPG, WebP, GIF & looping MP4 / MOV / M4V", "muted"), True, True, 4)
    tab_fb.pack_start(deb_row, False, False, 2)
    tab_fb.pack_start(Gtk.Separator(orientation=Gtk.Orientation.HORIZONTAL), False, False, 2)

    profiles_list: list[dict[str, Any]] = [
        dict(p) for p in current_cfg.get("Profiles", []) if isinstance(p, dict) and p.get("Name")
    ]
    prof_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    prof_row.pack_start(make_label("Profile:", bold=True), False, False, 0)
    cmb_prof = Gtk.ComboBoxText.new_with_entry()
    for pr in profiles_list:
        cmb_prof.append_text(str(pr["Name"]))
    if profiles_list:
        cmb_prof.set_active(0)
    cmb_prof.get_child().set_placeholder_text("Profile name...")
    btn_prof_save = Gtk.Button(label="Save Profile")
    btn_prof_del = Gtk.Button(label="Delete Profile")

    def _reload_prof_combo(select_name: str = "") -> None:
        cmb_prof.remove_all()
        sel_idx = -1
        for i, pr in enumerate(profiles_list):
            nm = str(pr["Name"])
            cmb_prof.append_text(nm)
            if nm.lower() == select_name.lower():
                sel_idx = i
        if sel_idx >= 0:
            cmb_prof.set_active(sel_idx)
        elif select_name:
            cmb_prof.get_child().set_text(select_name)

    def _save_profile(*_a: Any) -> None:
        name = (cmb_prof.get_child().get_text() or "").strip()
        if not name:
            return
        pref_txt = (cmb_pref.get_active_text() or "").strip()
        snap = {
            "Name": name,
            "MainWallpaper": ent_main.get_text().strip(),
            "SecondaryWallpaper": ent_sec.get_text().strip(),
            "PreferredPrimaryId": "" if pref_txt in ("", "(Auto)") else _raw_id_from_label(pref_txt),
            "FitMode": cmb_fit.get_active_text() or "Fill",
            "TvMonitorRules": [
                {"ShortId": r[0], "Wallpaper": r[2], **({"FitMode": r[1]} if r[1].lower() != "default" else {})}
                for r in store_rules
            ],
            "ResolutionRules": [{"Width": int(r[0]), "Height": int(r[1]), "Wallpaper": r[2], "Label": f"{r[0]}x{r[1]}"} for r in store_res],
        }
        for i, existing in enumerate(profiles_list):
            if str(existing.get("Name", "")).lower() == name.lower():
                profiles_list[i] = snap
                _reload_prof_combo(name)
                return
        profiles_list.append(snap)
        _reload_prof_combo(name)

    def _del_profile(*_a: Any) -> None:
        name = (cmb_prof.get_child().get_text() or "").strip().lower()
        if not name:
            return
        profiles_list[:] = [p for p in profiles_list if str(p.get("Name", "")).lower() != name]
        cmb_prof.get_child().set_text("")
        _reload_prof_combo()

    btn_prof_save.connect("clicked", _save_profile)
    btn_prof_del.connect("clicked", _del_profile)
    prof_row.pack_start(cmb_prof, True, True, 0)
    prof_row.pack_start(btn_prof_save, False, False, 0)
    prof_row.pack_start(btn_prof_del, False, False, 0)
    tab_fb.pack_start(prof_row, False, False, 2)

    tab_fb.pack_start(
        make_label("Drag & drop images or videos directly onto any wallpaper box.", "muted"),
        False, False, 2,
    )

    # ------------------------------------------------------------
    # TAB 4: NETWORK
    # ------------------------------------------------------------
    tab_net = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
    tab_net.set_border_width(16)
    notebook.append_page(tab_net, Gtk.Label(label="Network"))

    chk_auto_fb = Gtk.CheckButton(label="Automatically switch to fallback wallpaper on open / untrusted Wi-Fi")
    chk_auto_fb.set_active(bool(current_cfg.get("AutoFallbackOnUntrustedNetwork", True)))
    tab_net.pack_start(chk_auto_fb, False, False, 0)

    net_hdr = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    net_hdr.pack_start(make_label("Connected, nearby & saved networks (double-click to toggle Trusted):", "muted"), True, True, 0)
    btn_net_ref = Gtk.Button(label="Refresh")
    net_hdr.pack_end(btn_net_ref, False, False, 0)
    tab_net.pack_start(net_hdr, False, False, 0)

    trusted_list: list[str] = [str(x).strip() for x in current_cfg.get("TrustedNetworks", []) if str(x).strip()]
    store_nets = Gtk.ListStore(str, str, str)
    net_cache: list[tuple[str, str, str]] = []

    def _is_trusted(nm: str) -> bool:
        nl = nm.lower()
        return any(t.lower() == nl for t in trusted_list if t.strip())

    def _set_trusted(nm: str, flag: bool) -> None:
        if not nm:
            return
        nl = nm.lower()
        if flag:
            if not _is_trusted(nm):
                trusted_list.append(nm)
        else:
            trusted_list[:] = [t for t in trusted_list if t.lower() != nl]

    def _reload_nets(rescan: bool = False) -> None:
        nonlocal net_cache
        if rescan and on_list_networks is not None:
            net_cache = list(on_list_networks())
        rows = list(net_cache)
        existing_low = {r[0].lower() for r in rows}
        for tn in trusted_list:
            if tn.lower() not in existing_low:
                rows.append((tn, "Saved", "Allowlist"))
        store_nets.clear()
        for nm, st, ct in rows:
            trust_lbl = "Trusted (allowlist)" if _is_trusted(nm) else (ct if ct in ("Private", "Domain") else ("Public (untrusted)" if ct == "Public" else "Not trusted"))
            store_nets.append([nm, st, trust_lbl])

    tv_nets = Gtk.TreeView(model=store_nets)
    tv_nets.append_column(Gtk.TreeViewColumn("Network / Wi-Fi", Gtk.CellRendererText(), text=0))
    tv_nets.append_column(Gtk.TreeViewColumn("Status", Gtk.CellRendererText(), text=1))
    tv_nets.append_column(Gtk.TreeViewColumn("Trust", Gtk.CellRendererText(), text=2))
    sw_nets = Gtk.ScrolledWindow()
    sw_nets.set_min_content_height(180)
    sw_nets.add(tv_nets)
    tab_net.pack_start(sw_nets, True, True, 0)

    def _on_net_dbl(_tv: Any, path: Any, _col: Any) -> None:
        it = store_nets.get_iter(path)
        nm = store_nets.get_value(it, 0)
        _set_trusted(nm, not _is_trusted(nm))
        _reload_nets(False)

    tv_nets.connect("row-activated", _on_net_dbl)
    btn_net_ref.connect("clicked", lambda *_a: _reload_nets(True))

    net_edit = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
    ent_net_add = Gtk.Entry()
    ent_net_add.set_placeholder_text("Optional: type network name...")
    btn_net_trust = Gtk.Button(label="Trust / Add")
    btn_net_untrust = Gtk.Button(label="Untrust")

    def _net_btn(flag: bool) -> None:
        nm = ent_net_add.get_text().strip()
        if not nm:
            _model, it = tv_nets.get_selection().get_selected()
            if it:
                nm = store_nets.get_value(it, 0)
        if nm:
            _set_trusted(nm, flag)
            ent_net_add.set_text("")
            _reload_nets(False)

    btn_net_trust.connect("clicked", lambda *_a: _net_btn(True))
    btn_net_untrust.connect("clicked", lambda *_a: _net_btn(False))
    net_edit.pack_start(ent_net_add, True, True, 0)
    net_edit.pack_start(btn_net_trust, False, False, 0)
    net_edit.pack_start(btn_net_untrust, False, False, 0)
    tab_net.pack_start(net_edit, False, False, 0)
    _reload_nets(True)

    # ------------------------------------------------------------
    # Bottom action bar
    # ------------------------------------------------------------
    bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    btn_folder = Gtk.Button(label="Open Folder")
    btn_log = Gtk.Button(label="Open Log")
    btn_export = Gtk.Button(label="Export...")
    btn_import = Gtk.Button(label="Import...")
    lbl_auto = make_label("Changes save automatically", "muted")
    btn_close = Gtk.Button(label="Close")
    btn_close.get_style_context().add_class("primary")

    def _build_out_cfg(flush_entries: bool = False) -> dict[str, Any]:
        if flush_entries:
            _upsert_rule()
            _add_pre()
            _add_res()
            typed_net = ent_net_add.get_text().strip()
            if typed_net:
                _set_trusted(typed_net, True)
                ent_net_add.set_text("")
        pref_txt = (cmb_pref.get_active_text() or "").strip()
        pref_out = "" if pref_txt in ("", "(Auto)") else _raw_id_from_label(pref_txt)
        raw_log_max = current_cfg.get("LogMaxBytes", 1048576)
        return {
            "AutoFallbackOnUntrustedNetwork": chk_auto_fb.get_active(),
            "ForceFallbackWallpaper": chk_force_fb.get_active(),
            "PauseAutoSwitching": chk_pause.get_active(),
            "PauseAnimatedOnFullscreen": chk_pause_fs.get_active(),
            "PauseAnimatedOnBattery": chk_batt.get_active(),
            "EnableHotkeys": bool(current_cfg.get("EnableHotkeys", False)),
            "SyncLockScreen": bool(current_cfg.get("SyncLockScreen", False)),
            "FitMode": cmb_fit.get_active_text() or "Fill",
            "FallbackWallpaper": cmb_fb.get_child().get_text().strip(),
            "LockScreenWallpaper": str(current_cfg.get("LockScreenWallpaper", "") or ""),
            "MainWallpaper": ent_main.get_text().strip(),
            "SecondaryWallpaper": ent_sec.get_text().strip(),
            "PreferredPrimaryId": pref_out,
            "TrustedNetworks": list(trusted_list),
            "KnownSecondaryIds": list(current_cfg.get("KnownSecondaryIds", [])),
            "TvMonitorRules": [
                {"ShortId": r[0], "Wallpaper": r[2], **({"FitMode": r[1]} if r[1].lower() != "default" else {})}
                for r in store_rules
            ],
            "ResolutionRules": [{"Width": int(r[0]), "Height": int(r[1]), "Wallpaper": r[2], "Label": f"{r[0]}x{r[1]}"} for r in store_res],
            "MainWallpaperPresets": [{"Label": r[0], "Wallpaper": r[1]} for r in store_pre],
            "Profiles": list(profiles_list),
            "DebounceMs": int(spin_deb.get_value()),
            "ShowTrayIcon": chk_tray.get_active(),
            "LogMaxBytes": 1048576 if raw_log_max is None else max(0, int(raw_log_max)),
        }

    base_status_text = status_text if status_text else "Configure per-monitor wallpapers, presets, profiles, and fallback."
    auto_state: dict[str, Any] = {"init": True, "timer": None, "status_timer": None}

    def _valid_or_empty(val: str) -> bool:
        t = (val or "").strip()
        if not t:
            return True
        return os.path.isfile(_resolve_display_path(base_dir, t))

    def _reset_status() -> bool:
        auto_state["status_timer"] = None
        lbl_status.set_text(base_status_text)
        return False

    def _flash_status(msg: str) -> None:
        if auto_state["status_timer"] is not None:
            try:
                GLib.source_remove(auto_state["status_timer"])
            except Exception:
                pass
        lbl_status.set_text(msg)
        auto_state["status_timer"] = GLib.timeout_add(1400, _reset_status)

    def _auto_save_now(from_typing: bool = False) -> bool:
        if auto_state["timer"] is not None:
            try:
                GLib.source_remove(auto_state["timer"])
            except Exception:
                pass
            auto_state["timer"] = None
        if auto_state["init"] or on_save is None:
            return False
        if from_typing:
            for val in (ent_main.get_text(), ent_sec.get_text(), cmb_fb.get_child().get_text()):
                if not _valid_or_empty(val):
                    return False
        out_cfg = _build_out_cfg(flush_entries=False)
        result_box[0] = out_cfg
        on_save(out_cfg)
        _flash_status(f"Saved  ·  {status_text}" if status_text else "Saved  ·  All changes applied")
        return False

    def _schedule_auto_save(*_a: Any) -> None:
        if auto_state["init"] or on_save is None:
            return
        if auto_state["timer"] is not None:
            try:
                GLib.source_remove(auto_state["timer"])
            except Exception:
                pass
        auto_state["timer"] = GLib.timeout_add(350, lambda: _auto_save_now(True))

    # Wire instant auto-save to discrete controls and debounced auto-save to text entries
    for chk in (chk_auto_fb, chk_force_fb, chk_pause, chk_pause_fs, chk_batt, chk_tray):
        chk.connect("toggled", lambda *_a: _auto_save_now(False))
    for cmb in (cmb_pref, cmb_fit):
        cmb.connect("changed", lambda *_a: _auto_save_now(False))
    for ent in (ent_main, ent_sec, cmb_fb.get_child()):
        ent.connect("changed", _schedule_auto_save)
    spin_deb.connect("value-changed", _schedule_auto_save)
    cmb_fb.connect("changed", lambda *_a: _auto_save_now(False) if cmb_fb.get_active() >= 0 else None)
    btn_rule_add.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_rule_del.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_pre_add.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_pre_del.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_radd.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_rdel.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_prof_save.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_prof_del.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_net_trust.connect("clicked", lambda *_a: _auto_save_now(False))
    btn_net_untrust.connect("clicked", lambda *_a: _auto_save_now(False))
    tv_nets.connect("row-activated", lambda *_a: _auto_save_now(False))

    def _on_export(*_a: Any) -> None:
        dlg = Gtk.FileChooserDialog(title="Export WallShift Config Backup", parent=win, action=Gtk.FileChooserAction.SAVE)
        dlg.add_buttons(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_SAVE, Gtk.ResponseType.OK)
        dlg.set_do_overwrite_confirmation(True)
        dlg.set_current_name("wallshift-backup.json")
        flt = Gtk.FileFilter()
        flt.set_name("JSON backup (*.json)")
        flt.add_pattern("*.json")
        dlg.add_filter(flt)
        if dlg.run() == Gtk.ResponseType.OK:
            dest = Path(dlg.get_filename())
            if dest.suffix.lower() != ".json":
                dest = dest.with_suffix(".json")
            try:
                dest.write_text(json.dumps({"Wallpaper": _build_out_cfg()}, indent=4) + "\n", encoding="utf-8")
            except Exception:
                pass
        dlg.destroy()

    def _on_import(*_a: Any) -> None:
        dlg = Gtk.FileChooserDialog(title="Import WallShift Config Backup", parent=win, action=Gtk.FileChooserAction.OPEN)
        dlg.add_buttons(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_OPEN, Gtk.ResponseType.OK)
        flt = Gtk.FileFilter()
        flt.set_name("JSON backup (*.json)")
        flt.add_pattern("*.json")
        dlg.add_filter(flt)
        chosen = None
        if dlg.run() == Gtk.ResponseType.OK:
            chosen = dlg.get_filename()
        dlg.destroy()
        if not chosen or not os.path.isfile(chosen):
            return
        try:
            loaded = json.loads(Path(chosen).read_text(encoding="utf-8"))
            if not isinstance(loaded, dict) or not isinstance(loaded.get("Wallpaper"), dict):
                return
            if config_path is not None:
                config_path.parent.mkdir(parents=True, exist_ok=True)
                config_path.write_text(json.dumps(loaded, indent=4) + "\n", encoding="utf-8")
            result_box[0] = loaded["Wallpaper"]
            if on_imported is not None:
                on_imported(chosen)
            win.destroy()
        except Exception:
            pass

    def _open_path(target: Path) -> None:
        if target.exists():
            subprocess.Popen(["xdg-open", str(target)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def _on_close(*_a: Any) -> None:
        if auto_state["timer"] is not None:
            _auto_save_now(True)
        win.destroy()

    def _on_destroy(*_a: Any) -> None:
        for key in ("timer", "status_timer"):
            if auto_state[key] is not None:
                try:
                    GLib.source_remove(auto_state[key])
                except Exception:
                    pass
                auto_state[key] = None
        if Gtk.main_level() > 0:
            Gtk.main_quit()

    btn_folder.connect("clicked", lambda *_a: _open_path(base_dir))
    btn_log.connect("clicked", lambda *_a: _open_path(base_dir / "WallShift.log"))
    btn_export.connect("clicked", _on_export)
    btn_import.connect("clicked", _on_import)
    btn_close.connect("clicked", _on_close)
    bar.pack_start(btn_folder, False, False, 0)
    bar.pack_start(btn_log, False, False, 0)
    bar.pack_start(btn_export, False, False, 0)
    bar.pack_start(btn_import, False, False, 0)
    bar.pack_end(btn_close, False, False, 0)
    bar.pack_end(lbl_auto, False, False, 8)
    outer.pack_start(bar, False, False, 2)

    auto_state["init"] = False
    win.connect("destroy", _on_destroy)
    win.show_all()

    if on_save is None or getattr(open_settings_dialog, "_run_loop", False):
        Gtk.main()
    return result_box[0]
