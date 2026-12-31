#!/usr/bin/env python3
"""
Lightweight GTK4 + GStreamer video wallpaper player for WallShift on GNOME Wayland.

Spawns a borderless, muted, seamlessly looping window per monitor.
Title format: WallShiftVideo:<connector>:<x>:<y>:<width>:<height>
The companion GNOME Shell extension (wallshift-video@wallshift) pins this window
onto the desktop background layer behind windows and desktop icons.
"""

from __future__ import annotations

import argparse
import os
import signal
import sys
from pathlib import Path


def _parse_args() -> argparse.Namespace:
    p = argparse.ArgumentParser(description="WallShift GTK4 video wallpaper player")
    p.add_argument("--connector", required=True, help="Target monitor connector (e.g. Meta-1)")
    p.add_argument("--x", type=int, default=0)
    p.add_argument("--y", type=int, default=0)
    p.add_argument("--width", type=int, default=1280)
    p.add_argument("--height", type=int, default=720)
    p.add_argument("--path", required=True, help="Path to video/gif file")
    p.add_argument("--max-fps", type=int, default=30, help="Cap playback framerate (0 = uncapped)")
    p.add_argument("--test-seconds", type=float, default=0.0, help="Auto-quit after N seconds (for testing)")
    return p.parse_args()


def main() -> int:
    args = _parse_args()
    media_path = Path(args.path).expanduser().resolve()
    if not media_path.is_file():
        print(f"ERROR: Media file not found: {media_path}", file=sys.stderr)
        return 2

    import gi
    gi.require_version("Gtk", "4.0")
    gi.require_version("Gdk", "4.0")
    gi.require_version("Gst", "1.0")
    from gi.repository import Gdk, GLib, Gst, Gtk

    Gst.init(None)

    sink = Gst.ElementFactory.make("gtk4paintablesink", "ws_sink")
    if sink is None:
        print(
            "ERROR: GStreamer element 'gtk4paintablesink' not found. "
            "Install: sudo apt install -y gstreamer1.0-gtk4 gstreamer1.0-libav gstreamer1.0-plugins-bad",
            file=sys.stderr,
        )
        return 3

    playbin = Gst.ElementFactory.make("playbin3", "ws_playbin") or Gst.ElementFactory.make("playbin", "ws_playbin")
    if playbin is None:
        print("ERROR: GStreamer playbin element not available.", file=sys.stderr)
        return 3

    # Build a lightweight scaling/framerate-capping bin so 4K60 loops don't hammer
    # GTK4/Shell/RDP upload bandwidth on smaller monitors or software-rendered VMs.
    video_sink_el: Gst.Element = sink
    try:
        vr = Gst.ElementFactory.make("videorate", "ws_vr") if args.max_fps > 0 else None
        vs = Gst.ElementFactory.make("videoscale", "ws_vs")
        cf = Gst.ElementFactory.make("capsfilter", "ws_cf")
        if vs is not None and cf is not None:
            bin_ = Gst.Bin.new("ws_sink_bin")
            max_w = max(1, int(args.width))
            max_h = max(1, int(args.height))
            cf.set_property("caps", Gst.Caps.from_string(f"video/x-raw,width=[1,{max_w}],height=[1,{max_h}]"))
            chain: list[Gst.Element] = []
            if vr is not None:
                vr.set_property("drop-only", True)
                vr.set_property("max-rate", int(args.max_fps))
                chain.append(vr)
            chain.extend([vs, cf, sink])
            for el in chain:
                bin_.add(el)
            linked = all(chain[i].link(chain[i + 1]) for i in range(len(chain) - 1))
            if linked:
                ghost = Gst.GhostPad.new("sink", chain[0].get_static_pad("sink"))
                bin_.add_pad(ghost)
                video_sink_el = bin_
    except Exception:
        video_sink_el = sink

    fake_audio = Gst.ElementFactory.make("fakesink", "ws_audio_sink")
    playbin.set_property("uri", media_path.as_uri())
    playbin.set_property("video-sink", video_sink_el)
    if fake_audio is not None:
        playbin.set_property("audio-sink", fake_audio)
    playbin.set_property("mute", True)
    playbin.set_property("volume", 0.0)

    paintable = sink.get_property("paintable")
    if paintable is None:
        print("ERROR: gtk4paintablesink did not expose a Gdk.Paintable.", file=sys.stderr)
        return 4

    safe_conn = "".join(ch if ch.isalnum() or ch in ("-", "_") else "-" for ch in args.connector.lower())
    app_id = f"io.wallshift.video.{safe_conn}"
    win_title = f"WallShiftVideo:{args.connector}:{args.x}:{args.y}:{args.width}:{args.height}"

    app = Gtk.Application(application_id=app_id)
    state: dict[str, object] = {"quitting": False, "err": 0}

    def _shutdown(*_a: object) -> None:
        if state["quitting"]:
            return
        state["quitting"] = True
        try:
            playbin.set_state(Gst.State.NULL)
        except Exception:
            pass
        app.quit()

    def _on_bus_message(_bus: object, msg: Gst.Message) -> bool:
        t = msg.type
        if t == Gst.MessageType.EOS:
            playbin.seek_simple(
                Gst.Format.TIME,
                Gst.SeekFlags.FLUSH | Gst.SeekFlags.KEY_UNIT,
                0,
            )
            playbin.set_state(Gst.State.PLAYING)
        elif t == Gst.MessageType.ERROR:
            err, debug = msg.parse_error()
            print(f"ERROR: GStreamer playback error: {err} ({debug})", file=sys.stderr, flush=True)
            state["err"] = 5
            _shutdown()
        return True

    def _on_activate(gtk_app: Gtk.Application) -> None:
        css = Gtk.CssProvider()
        css.load_from_data(b"window.ws-video { background-color: #101219; }")
        disp = Gdk.Display.get_default()
        if disp is not None:
            Gtk.StyleContext.add_provider_for_display(
                disp, css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
            )

        win = Gtk.ApplicationWindow(application=gtk_app)
        win.set_title(win_title)
        win.set_decorated(False)
        win.set_default_size(max(1, args.width), max(1, args.height))
        win.set_size_request(max(1, args.width), max(1, args.height))
        win.set_resizable(False)
        win.add_css_class("ws-video")

        pic = Gtk.Picture.new_for_paintable(paintable)
        pic.set_content_fit(Gtk.ContentFit.COVER)
        pic.set_can_shrink(True)
        pic.set_hexpand(True)
        pic.set_vexpand(True)
        win.set_child(pic)
        win.present()

        bus = playbin.get_bus()
        bus.add_signal_watch()
        bus.connect("message", _on_bus_message)
        playbin.set_state(Gst.State.PLAYING)

        if args.test_seconds > 0:
            GLib.timeout_add(int(args.test_seconds * 1000), lambda: (_shutdown(), False)[1])

    app.connect("activate", _on_activate)
    signal.signal(signal.SIGTERM, _shutdown)
    signal.signal(signal.SIGINT, _shutdown)

    # Also exit gracefully if parent died? No, systemd/daemon stops us explicitly via SIGTERM.
    _ = os.environ.get("WAYLAND_DISPLAY")
    rc = app.run(None)
    try:
        playbin.set_state(Gst.State.NULL)
    except Exception:
        pass
    return int(state["err"]) if state["err"] else int(rc)


if __name__ == "__main__":
    sys.exit(main())
