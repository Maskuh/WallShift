#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct SettingsMonitorItem {
    std::wstring shortId;
    std::wstring label;
};

struct SettingsCallbacks {
    void (*onIdentify)();
    void (*onSaved)();
};

struct SettingsTvRule { std::wstring shortId, wallpaper; };
struct SettingsResRule { int width = 0, height = 0; std::wstring wallpaper; };
struct SettingsPreset { std::wstring label, wallpaper; };

struct SettingsData {
    bool autoFallback = true;
    bool forceFallback = false;
    bool pauseAutoSwitching = false;
    bool pauseAnimatedOnFullscreen = true;
    bool showTrayIcon = true;
    int debounceMs = 150;
    std::wstring fallbackWallpaper;
    std::wstring mainWallpaper;
    std::wstring secondaryWallpaper;
    std::wstring preferredPrimaryId;
    std::vector<SettingsTvRule> tvRules;
    std::vector<SettingsResRule> resRules;
    std::vector<SettingsPreset> presets;
};

// Opens (or focuses if already open) the native dark 3-tab Settings window.
// Returns true if user clicked Save & Apply (and updated `data`).
void ShowNativeSettingsDialog(
    HWND owner,
    HINSTANCE hInst,
    const std::wstring& rootDir,
    const std::wstring& logPath,
    const std::wstring& iconPath,
    const std::vector<SettingsMonitorItem>& monitors,
    const SettingsData& initial,
    void (*onIdentify)(),
    void (*onSave)(const SettingsData& updated)
);
