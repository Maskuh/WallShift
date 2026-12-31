#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct SettingsMonitorItem {
    std::wstring shortId;
    std::wstring label;
};

struct SettingsTvRule { std::wstring shortId, wallpaper; };
struct SettingsResRule { int width = 0, height = 0; std::wstring wallpaper; };
struct SettingsPreset { std::wstring label, wallpaper; };

struct SettingsProfile {
    std::wstring name;
    std::wstring mainWallpaper;
    std::wstring secondaryWallpaper;
    std::wstring preferredPrimaryId;
    std::wstring fitMode = L"Fill";
    std::vector<SettingsTvRule> tvRules;
    std::vector<SettingsResRule> resRules;
};

struct SettingsData {
    bool autoFallback = true;
    bool forceFallback = false;
    bool pauseAutoSwitching = false;
    bool pauseAnimatedOnFullscreen = true;
    bool showTrayIcon = true;
    int debounceMs = 150;
    std::wstring fitMode = L"Fill";          // Fill, Fit, Stretch, Center, Span
    int slideshowMinutes = 0;                // 0 = off
    bool slideshowShuffle = true;
    std::wstring fallbackWallpaper;
    std::wstring mainWallpaper;
    std::wstring secondaryWallpaper;
    std::wstring preferredPrimaryId;
    std::vector<SettingsTvRule> tvRules;
    std::vector<SettingsResRule> resRules;
    std::vector<SettingsPreset> presets;
    std::vector<SettingsProfile> profiles;
};

// Opens (or focuses if already open) the native dark 3-tab Settings window.
void ShowNativeSettingsDialog(
    HWND owner,
    HINSTANCE hInst,
    const std::wstring& rootDir,
    const std::wstring& configPath,
    const std::wstring& logPath,
    const std::wstring& iconPath,
    const std::vector<SettingsMonitorItem>& monitors,
    const SettingsData& initial,
    void (*onIdentify)(),
    void (*onSave)(const SettingsData& updated),
    void (*onImported)(const std::wstring& importedPath)
);
