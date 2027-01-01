#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct SettingsMonitorItem {
    std::wstring shortId;
    std::wstring label;
};

struct SettingsNetworkItem {
    std::wstring name;
    std::wstring status;    // Connected, Nearby, Saved
    std::wstring category;  // Private, Domain, Public, Saved
    bool trusted = false;
};

struct SettingsTvRule { std::wstring shortId, wallpaper, fitMode; };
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
    bool pauseAnimatedOnBattery = true;
    bool enableHotkeys = false;
    bool syncLockScreen = false;
    bool showTrayIcon = true;
    int debounceMs = 150;
    std::wstring fitMode = L"Fill";          // Fill, Fit, Stretch, Center, Span
    std::wstring fallbackWallpaper;
    std::wstring lockScreenWallpaper;        // Empty = use fallbackWallpaper
    std::wstring mainWallpaper;
    std::wstring secondaryWallpaper;
    std::wstring preferredPrimaryId;
    std::vector<std::wstring> trustedNetworks;
    std::vector<SettingsTvRule> tvRules;
    std::vector<SettingsResRule> resRules;
    std::vector<SettingsPreset> presets;
    std::vector<SettingsProfile> profiles;
    // Read-only live status displayed in the Settings header
    std::wstring statusText;
    bool statusFallback = false;
};

// Opens (or focuses if already open) the native dark 4-tab Settings window.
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
    void (*onImported)(const std::wstring& importedPath),
    std::vector<SettingsNetworkItem> (*onListNetworks)()
);

// Updates the live header status text/color while Settings is open.
void UpdateNativeSettingsStatus(const std::wstring& statusText, bool isFallback);
