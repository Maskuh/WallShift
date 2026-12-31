/*
 * WallShift Video Wallpaper — GNOME Shell 46-50 Extension
 *
 * Detects borderless GTK4 helper windows whose title starts with:
 *   WallShiftVideo:<connector>:<x>:<y>:<width>:<height>
 * Pins them at desktop background level (below normal windows & DING icons),
 * makes them click-through, sticks them on all workspaces, and hides them
 * from Alt-Tab / Activities Overview.
 *
 * Also exports a tiny session D-Bus interface (org.wallshift.Video at
 * /org/wallshift/Video) so wallshift.py can verify the extension is live and
 * query which monitors currently have a fullscreen window.
 */
'use strict';

import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const TITLE_PREFIX = 'WallShiftVideo:';

const DBUS_XML = `
<node>
  <interface name="org.wallshift.Video">
    <method name="Ping">
      <arg type="s" direction="out" name="status"/>
    </method>
    <method name="Refresh">
      <arg type="b" direction="out" name="ok"/>
    </method>
    <method name="GetFullscreenConnectors">
      <arg type="ai" direction="out" name="monitorIndices"/>
    </method>
  </interface>
</node>`;

export default class WallShiftVideoExtension extends Extension {
    enable() {
        this._managed = new Map(); // Meta.Window -> { connector, x, y, w, h, signals: [] }
        this._origGetWindowActors = null;
        this._displaySignals = [];
        this._dbus = null;
        this._timers = new Set();

        // Hide WallShift video windows from Overview / window actor lists
        if (Shell.Global.prototype.get_window_actors) {
            this._origGetWindowActors = Shell.Global.prototype.get_window_actors;
            const self = this;
            Shell.Global.prototype.get_window_actors = function () {
                const list = self._origGetWindowActors.apply(this, []);
                return list.filter(actor => {
                    const win = actor.get_meta_window?.();
                    return !(win && self._managed.has(win));
                });
            };
        }

        // Watch newly created windows
        this._displaySignals.push(
            global.display.connect('window-created', (_disp, win) => {
                this._maybeAdoptLater(win);
            })
        );

        // Scan any already-open video windows
        for (const actor of (this._origGetWindowActors ? this._origGetWindowActors.apply(global, []) : global.get_window_actors())) {
            const win = actor.get_meta_window?.();
            if (win) {
                this._maybeAdopt(win);
            }
        }

        // Export tiny session D-Bus service
        this._dbus = Gio.DBusExportedObject.wrapJSObject(DBUS_XML, this);
        this._dbus.export(Gio.DBus.session, '/org/wallshift/Video');
        this._busNameId = Gio.bus_own_name_on_connection(
            Gio.DBus.session,
            'org.wallshift.Video',
            Gio.BusNameOwnerFlags.REPLACE,
            null,
            null
        );
    }

    disable() {
        if (this._busNameId) {
            Gio.bus_unown_name(this._busNameId);
            this._busNameId = 0;
        }
        if (this._dbus) {
            this._dbus.unexport();
            this._dbus = null;
        }
        for (const tid of this._timers) {
            GLib.source_remove(tid);
        }
        this._timers.clear();
        for (const sid of this._displaySignals) {
            global.display.disconnect(sid);
        }
        this._displaySignals = [];
        for (const [win, info] of this._managed.entries()) {
            for (const sid of info.signals) {
                try {
                    win.disconnect(sid);
                } catch (_e) {}
            }
            const actor = win.get_compositor_private?.();
            if (actor) {
                try {
                    actor.set_reactive(true);
                } catch (_e) {}
            }
        }
        this._managed.clear();
        if (this._origGetWindowActors) {
            Shell.Global.prototype.get_window_actors = this._origGetWindowActors;
            this._origGetWindowActors = null;
        }
    }

    // D-Bus methods
    Ping() {
        return 'ok';
    }

    Refresh() {
        const actors = this._origGetWindowActors
            ? this._origGetWindowActors.apply(global, [])
            : global.get_window_actors();
        for (const actor of actors) {
            const win = actor.get_meta_window?.();
            if (win) {
                this._maybeAdopt(win);
            }
        }
        for (const win of this._managed.keys()) {
            this._applyPlacement(win);
        }
        return true;
    }

    GetFullscreenConnectors() {
        const indices = new Set();
        const actors = this._origGetWindowActors
            ? this._origGetWindowActors.apply(global, [])
            : global.get_window_actors();
        for (const actor of actors) {
            const win = actor.get_meta_window?.();
            if (!win || this._managed.has(win)) {
                continue;
            }
            if (win.is_fullscreen?.()) {
                const idx = win.get_monitor?.();
                if (idx !== undefined && idx >= 0) {
                    indices.add(idx);
                }
            }
        }
        return Array.from(indices);
    }

    _maybeAdoptLater(win) {
        this._maybeAdopt(win);
        // Title may be set slightly after window-created on Wayland
        const tid = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 80, () => {
            this._timers.delete(tid);
            this._maybeAdopt(win);
            return GLib.SOURCE_REMOVE;
        });
        this._timers.add(tid);
    }

    _parseTitle(win) {
        const title = win.get_title?.() || '';
        if (!title.startsWith(TITLE_PREFIX)) {
            return null;
        }
        const parts = title.substring(TITLE_PREFIX.length).split(':');
        if (parts.length < 5) {
            return null;
        }
        const connector = parts[0];
        const x = parseInt(parts[1], 10);
        const y = parseInt(parts[2], 10);
        const w = parseInt(parts[3], 10);
        const h = parseInt(parts[4], 10);
        if ([x, y, w, h].some(n => Number.isNaN(n)) || w <= 0 || h <= 0) {
            return null;
        }
        return {connector, x, y, w, h};
    }

    _maybeAdopt(win) {
        const parsed = this._parseTitle(win);
        if (!parsed) {
            return;
        }
        if (this._managed.has(win)) {
            Object.assign(this._managed.get(win), parsed);
            this._applyPlacement(win);
            return;
        }
        const info = {...parsed, signals: []};
        this._managed.set(win, info);

        info.signals.push(win.connect('notify::title', () => {
            const p = this._parseTitle(win);
            if (p) {
                Object.assign(info, p);
                this._applyPlacement(win);
            }
        }));
        info.signals.push(win.connect_after('raised', () => {
            try {
                win.lower();
            } catch (_e) {}
        }));
        info.signals.push(win.connect('notify::above', () => {
            if (win.above) {
                try {
                    win.unmake_above();
                } catch (_e) {}
            }
        }));
        info.signals.push(win.connect('notify::minimized', () => {
            if (win.minimized) {
                try {
                    win.unminimize();
                } catch (_e) {}
            }
        }));
        info.signals.push(win.connect('unmanaged', () => {
            this._managed.delete(win);
        }));

        this._applyPlacement(win);
        const tid = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 180, () => {
            this._timers.delete(tid);
            if (this._managed.has(win)) {
                this._applyPlacement(win);
            }
            return GLib.SOURCE_REMOVE;
        });
        this._timers.add(tid);
    }

    _applyPlacement(win) {
        const info = this._managed.get(win);
        if (!info) {
            return;
        }
        try {
            win.set_type?.(Meta.WindowType.DESKTOP);
        } catch (_e) {}
        try {
            win.stick();
        } catch (_e) {}
        try {
            if (win.is_maximized?.()) {
                win.unmaximize();
            }
        } catch (_e) {}
        try {
            win.move_resize_frame(true, info.x, info.y, info.w, info.h);
        } catch (_e) {
            try {
                win.move_frame(true, info.x, info.y);
            } catch (_e2) {}
        }
        try {
            win.lower();
        } catch (_e) {}
        const actor = win.get_compositor_private?.();
        if (actor) {
            try {
                actor.set_reactive(false);
            } catch (_e) {}
        }
    }
}
