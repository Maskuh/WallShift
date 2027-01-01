# WallShift for Linux

Lightweight per-monitor wallpaper switcher for **GNOME (Wayland/X11)**, **KDE Plasma**, **Sway**, **Hyprland**, and **X11**.

## Install

**`.deb` (recommended):**
```bash
sudo apt install ./wallshift_2.4.1_all.deb
systemctl --user enable --now wallshift.service

# Optional: native video wallpapers on GNOME Shell 46-50 Wayland
gnome-extensions enable wallshift-video@wallshift
```

**From source (no `sudo`):**
```bash
./linux/install.sh
```

## CLI

```bash
wallshift --settings            # Open dark Settings UI
wallshift --list-monitors       # Show detected monitors & IDs
wallshift --identify            # Flash monitor IDs on each screen
wallshift --status              # Print resolved assignments as JSON
wallshift --apply-once --force  # Apply rules once immediately
wallshift --toggle-fallback     # Toggle fallback override
wallshift --toggle-pause        # Pause / resume switching
wallshift --toggle-icons        # Toggle desktop icons
```

## Uninstall

```bash
sudo apt remove wallshift       # Keeps ~/.local/share/wallshift/
./linux/uninstall.sh            # Keeps user data
./linux/uninstall.sh --purge    # Removes user data too
```
