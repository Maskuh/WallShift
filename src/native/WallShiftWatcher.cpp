// ============================================================
// WallShiftWatcher.cpp
// Pure native Win32 C++17 watcher, tray icon, rule engine, Settings UI, and video daemon launcher.
// Zero PowerShell, zero .NET, zero WPF running in the background (~2-4 MB static RAM).
// ============================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <winsock2.h>
#include <iphlpapi.h>
#include <dbt.h>
#include <netlistmgr.h>
#include <ocidl.h>
#include <objbase.h>
#include <oleauto.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <roapi.h>
#include <wincodec.h>
#include <winhttp.h>
#include <wlanapi.h>
#include <windows.storage.h>
#include <windows.system.userprofile.h>
#include "SettingsDialog.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wlanapi.lib")
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "windowscodecs.lib")

static const wchar_t* WALLSHIFT_VERSION = L"2.4.3";

// ------------------------------------------------------------
// COM IDesktopWallpaper (Windows 8+)
// ------------------------------------------------------------
MIDL_INTERFACE("B92B56A9-8B55-4E14-9A89-0199BBB6F93B")
IWallShiftDesktopWallpaper : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE SetWallpaper(LPCWSTR monitorID, LPCWSTR wallpaper) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetWallpaper(LPCWSTR monitorID, LPWSTR* wallpaper) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMonitorDevicePathAt(UINT monitorIndex, LPWSTR* monitorID) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMonitorDevicePathCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMonitorRECT(LPCWSTR monitorID, RECT* displayRect) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBackgroundColor(COLORREF color) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBackgroundColor(COLORREF* color) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPosition(int position) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPosition(int* position) = 0;
};

static const CLSID CLSID_WS_DesktopWallpaper = { 0xC2CF3110, 0x460E, 0x4FC1, { 0xB9, 0xD0, 0x8A, 0x1C, 0x0C, 0x9C, 0xC4, 0xBD } };
static const GUID GUID_DEVINTERFACE_MONITOR_WS = { 0xE6F07B5F, 0xEE97, 0x4A90, { 0xB0, 0x76, 0x33, 0xF5, 0x7B, 0xF4, 0xEA, 0xA7 } };
static const GUID GUID_DISPLAY_DEVICE_ARRIVAL_WS = { 0x1CA05180, 0xA699, 0x450A, { 0x9A, 0x0C, 0xDE, 0x4F, 0xBE, 0x3D, 0xDD, 0x89 } };

// ------------------------------------------------------------
// Constants
// ------------------------------------------------------------
static const wchar_t* MUTEX_NAME = L"Local\\WallShift_MonitorWatcher";
static const wchar_t* WND_CLASS = L"WallShiftNativeWatcherWnd";
static const wchar_t* IDENTIFY_CLASS = L"WallShiftIdentifyOverlayWnd";
static const UINT WM_TRAY = WM_APP + 1;
static const UINT WM_CONFIG_CHANGED = WM_APP + 2;
static const UINT WM_NETWORK_CHANGED = WM_APP + 4;
static const UINT_PTR TIMER_DEBOUNCE = 1;
static const UINT_PTR TIMER_SETTLE = 2;
static const UINT_PTR TIMER_IDENTIFY = 3;
static const UINT_PTR TIMER_TRIM = 4;
static const UINT_PTR TIMER_NET_SETTLE = 5;

static const int HOTKEY_FALLBACK = 1;
static const int HOTKEY_ICONS = 2;
static const int HOTKEY_IDENTIFY = 3;

enum MenuCmd {
    CMD_SETTINGS = 1001,
    CMD_REFRESH = 1002,
    CMD_TOGGLE_FALLBACK = 1003,
    CMD_TOGGLE_PAUSE = 1004,
    CMD_TOGGLE_ICONS = 1005,
    CMD_IDENTIFY = 1006,
    CMD_UPDATES = 1007,
    CMD_EXIT = 1008,
    CMD_MONITOR_BASE = 2000,
    CMD_MAINWP_BASE = 3000,
    CMD_PROFILE_BASE = 4000,
};

// ------------------------------------------------------------
// UTF-8 / string / path helpers
// ------------------------------------------------------------
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

static std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

static std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

static bool FileExistsW(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring GetFileNameW(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

static std::wstring GetStemW(const std::wstring& path) {
    std::wstring name = GetFileNameW(path);
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

static std::wstring GetExtLower(const std::wstring& path) {
    std::wstring name = GetFileNameW(path);
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? L"" : ToLower(name.substr(dot));
}

static std::wstring EscapeMenuAmp(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 4);
    for (wchar_t c : s) {
        if (c == L'&') out += L"&&";
        else out.push_back(c);
    }
    return out;
}

static bool IsAnimatedExt(const std::wstring& path) {
    std::wstring ext = GetExtLower(path);
    return ext == L".mp4" || ext == L".mov" || ext == L".wmv" || ext == L".m4v" || ext == L".gif";
}

static bool IsVideoExt(const std::wstring& path) {
    std::wstring ext = GetExtLower(path);
    return ext == L".mp4" || ext == L".mov" || ext == L".wmv" || ext == L".m4v";
}

static bool IsWallpaperExt(const std::wstring& path) {
    std::wstring ext = GetExtLower(path);
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".webp" || IsAnimatedExt(path);
}

static std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring p(buf);
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

static std::wstring ExpandEnv(const std::wstring& in) {
    wchar_t buf[2048]{};
    DWORD n = ExpandEnvironmentStringsW(in.c_str(), buf, 2048);
    return (n > 0 && n < 2048) ? std::wstring(buf) : in;
}

static std::wstring ResolveAssetPath(const std::wstring& root, const std::wstring& raw) {
    if (raw.empty()) return L"";
    std::wstring exp = ExpandEnv(raw);
    if (!PathIsRelativeW(exp.c_str())) return exp;
    return root + L"\\" + exp;
}

static std::wstring DefaultWindowsFallback() {
    const wchar_t* pref = L"C:\\Windows\\Web\\Wallpaper\\Windows\\img19.jpg";
    if (FileExistsW(pref)) return pref;
    const wchar_t* alt = L"C:\\Windows\\Web\\Wallpaper\\Windows\\img0.jpg";
    if (FileExistsW(alt)) return alt;
    return pref;
}

static std::wstring AnimatedBackdropPath(const std::wstring& root, const std::wstring& staticFallback) {
    std::wstring c1 = root + L"\\assets\\animated-placeholder.png";
    if (FileExistsW(c1)) return c1;
    std::wstring c2 = root + L"\\Photos\\animated-placeholder.png";
    if (FileExistsW(c2)) return c2;
    return staticFallback;
}

// ------------------------------------------------------------
// Minimal RFC 8259 JSON parser/serializer (zero external deps)
// ------------------------------------------------------------
struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double n = 0.0;
    std::wstring s;
    std::vector<JVal> arr;
    std::vector<std::pair<std::wstring, JVal>> obj;

    const JVal* get(const wchar_t* key) const {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    JVal* getMut(const wchar_t* key) {
        if (type != Obj) return nullptr;
        for (auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    void set(const std::wstring& key, const JVal& val) {
        if (type != Obj) { type = Obj; obj.clear(); }
        for (auto& kv : obj) {
            if (kv.first == key) { kv.second = val; return; }
        }
        obj.push_back({ key, val });
    }
};

class JsonParser {
    const std::string& src;
    size_t i = 0;

    void ws() { while (i < src.size() && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) ++i; }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) out.push_back((char)cp);
        else if (cp <= 0x7FF) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
        else if (cp <= 0xFFFF) { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
        else { out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
    }

    bool parseHex4(uint32_t& out) {
        if (i + 4 > src.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = src[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') out |= (uint32_t)(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') out |= (uint32_t)(10 + c - 'A');
            else return false;
        }
        return true;
    }

    bool parseStr(std::wstring& out) {
        if (i >= src.size() || src[i] != '"') return false;
        ++i;
        std::string buf;
        while (i < src.size()) {
            char c = src[i++];
            if (c == '"') { out = Utf8ToWide(buf); return true; }
            if (c == '\\' && i < src.size()) {
                char e = src[i++];
                if (e == '"' || e == '\\' || e == '/') buf.push_back(e);
                else if (e == 'b') buf.push_back('\b');
                else if (e == 'f') buf.push_back('\f');
                else if (e == 'n') buf.push_back('\n');
                else if (e == 'r') buf.push_back('\r');
                else if (e == 't') buf.push_back('\t');
                else if (e == 'u') {
                    uint32_t cp = 0;
                    if (!parseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 2 <= src.size() && src[i] == '\\' && src[i + 1] == 'u') {
                        i += 2;
                        uint32_t low = 0;
                        if (parseHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    appendUtf8(buf, cp);
                } else {
                    buf.push_back(e);
                }
            } else {
                buf.push_back(c);
            }
        }
        return false;
    }

public:
    explicit JsonParser(const std::string& s) : src(s) {
        if (src.size() >= 3 && (uint8_t)src[0] == 0xEF && (uint8_t)src[1] == 0xBB && (uint8_t)src[2] == 0xBF) i = 3;
    }

    bool parse(JVal& v) {
        ws();
        if (i >= src.size()) return false;
        char c = src[i];
        if (c == '{') {
            v.type = JVal::Obj; ++i; ws();
            if (i < src.size() && src[i] == '}') { ++i; return true; }
            while (i < src.size()) {
                ws();
                std::wstring key;
                if (!parseStr(key)) return false;
                ws();
                if (i >= src.size() || src[i] != ':') return false;
                ++i;
                JVal child;
                if (!parse(child)) return false;
                v.obj.push_back({ std::move(key), std::move(child) });
                ws();
                if (i < src.size() && src[i] == ',') { ++i; continue; }
                if (i < src.size() && src[i] == '}') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            v.type = JVal::Arr; ++i; ws();
            if (i < src.size() && src[i] == ']') { ++i; return true; }
            while (i < src.size()) {
                JVal child;
                if (!parse(child)) return false;
                v.arr.push_back(std::move(child));
                ws();
                if (i < src.size() && src[i] == ',') { ++i; continue; }
                if (i < src.size() && src[i] == ']') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c == '"') { v.type = JVal::Str; return parseStr(v.s); }
        if (src.compare(i, 4, "true") == 0) { v.type = JVal::Bool; v.b = true; i += 4; return true; }
        if (src.compare(i, 5, "false") == 0) { v.type = JVal::Bool; v.b = false; i += 5; return true; }
        if (src.compare(i, 4, "null") == 0) { v.type = JVal::Null; i += 4; return true; }
        if (c == '-' || isdigit((unsigned char)c)) {
            size_t start = i;
            if (src[i] == '-') ++i;
            while (i < src.size() && isdigit((unsigned char)src[i])) ++i;
            if (i < src.size() && src[i] == '.') { ++i; while (i < src.size() && isdigit((unsigned char)src[i])) ++i; }
            if (i < src.size() && (src[i] == 'e' || src[i] == 'E')) {
                ++i;
                if (i < src.size() && (src[i] == '+' || src[i] == '-')) ++i;
                while (i < src.size() && isdigit((unsigned char)src[i])) ++i;
            }
            v.type = JVal::Num;
            v.n = strtod(src.substr(start, i - start).c_str(), nullptr);
            return true;
        }
        return false;
    }
};

static std::string JsonEscape(const std::wstring& ws) {
    std::string u = WideToUtf8(ws);
    std::string out = "\"";
    for (unsigned char c : u) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\b') out += "\\b";
        else if (c == '\f') out += "\\f";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) { char buf[8]; snprintf(buf, 8, "\\u%04x", c); out += buf; }
        else out.push_back((char)c);
    }
    out.push_back('"');
    return out;
}

static void JsonSerialize(const JVal& v, std::string& out, int indent = 0) {
    std::string pad(indent * 4, ' ');
    std::string padIn((indent + 1) * 4, ' ');
    switch (v.type) {
    case JVal::Null: out += "null"; break;
    case JVal::Bool: out += (v.b ? "true" : "false"); break;
    case JVal::Num: {
        char buf[64];
        if (v.n == (double)(int64_t)v.n) snprintf(buf, sizeof(buf), "%lld", (long long)v.n);
        else snprintf(buf, sizeof(buf), "%g", v.n);
        out += buf;
        break;
    }
    case JVal::Str: out += JsonEscape(v.s); break;
    case JVal::Arr:
        if (v.arr.empty()) { out += "[]"; break; }
        out += "[\n";
        for (size_t k = 0; k < v.arr.size(); ++k) {
            out += padIn;
            JsonSerialize(v.arr[k], out, indent + 1);
            if (k + 1 < v.arr.size()) out += ",";
            out += "\n";
        }
        out += pad + "]";
        break;
    case JVal::Obj:
        if (v.obj.empty()) { out += "{}"; break; }
        out += "{\n";
        for (size_t k = 0; k < v.obj.size(); ++k) {
            out += padIn + JsonEscape(v.obj[k].first) + ": ";
            JsonSerialize(v.obj[k].second, out, indent + 1);
            if (k + 1 < v.obj.size()) out += ",";
            out += "\n";
        }
        out += pad + "}";
        break;
    }
}

// ------------------------------------------------------------
// Config structures
// ------------------------------------------------------------
struct TvRule { std::wstring shortId, wallpaper, fitMode; };
struct ResRule { int width = 0, height = 0; std::wstring wallpaper; };
struct Preset { std::wstring label, wallpaper; };

struct Config {
    bool autoFallback = true;
    bool forceFallback = false;
    bool pauseAutoSwitching = false;
    bool pauseAnimatedOnFullscreen = true;
    bool pauseAnimatedOnBattery = true;
    bool enableHotkeys = false;
    bool syncLockScreen = false;
    bool showTrayIcon = true;
    int debounceMs = 150;
    int logMaxBytes = 1048576;
    std::wstring fitMode = L"Fill";
    std::wstring fallbackWallpaper;
    std::wstring lockScreenWallpaper;
    std::wstring mainWallpaper;
    std::wstring secondaryWallpaper;
    std::wstring preferredPrimaryId;
    std::vector<std::wstring> trustedNetworks;
    std::set<std::wstring> knownSecondaryIds;
    std::vector<TvRule> tvRules;
    std::vector<ResRule> resRules;
    std::vector<Preset> presets;
    std::vector<SettingsProfile> profiles;
};

struct MonitorRec {
    std::wstring devicePath;
    std::wstring baseId;
    std::wstring uid;
    std::wstring shortId;
    RECT bounds{};
    bool hasBounds = false;
    bool isPrimary = false;
    int width() const { return hasBounds ? (bounds.right - bounds.left) : 0; }
    int height() const { return hasBounds ? (bounds.bottom - bounds.top) : 0; }
};

// ------------------------------------------------------------
// Globals
// ------------------------------------------------------------
static HINSTANCE g_hInst = nullptr;
static HWND g_hwnd = nullptr;
static HANDLE g_mutex = nullptr;
static HDEVNOTIFY g_notifyMon = nullptr;
static HDEVNOTIFY g_notifyDisp = nullptr;
static UINT g_wmTaskbarCreated = 0;

static std::wstring g_rootDir;
static std::wstring g_configPath;
static std::wstring g_logPath;
static std::wstring g_iconPath;
static std::wstring g_videoExePath;

static Config g_cfg;
static JVal g_rawRoot;
static IWallShiftDesktopWallpaper* g_dw = nullptr;
static NOTIFYICONDATAW g_nid{};
static bool g_trayActive = false;

static std::wstring g_lastSig;
static bool g_lastUseFallback = false;
static bool g_lastNetFallback = false;
static std::wstring g_lastNetSummary = L"unknown";
static std::map<std::wstring, std::wstring> g_lastAssignments;
static std::map<std::wstring, std::wstring> g_lastApplyPaths;
static std::vector<std::pair<std::wstring, std::wstring>> g_menuMonitors; // (label, shortId)
static std::vector<std::wstring> g_menuMainPaths;
static int g_appliedFitPos = -1;
static std::wstring g_lastLockSyncedPath;
static bool g_hotkeysActive = false;
static ULONGLONG g_lastSelfSaveTick = 0;

static std::wstring g_pendingReason;
static bool g_pendingRefreshNet = false;
static bool g_pendingForce = false;
static bool g_pendingReload = false;
static int g_settleAttempts = 0;
static int g_netSettleAttempts = 0;
static bool g_closing = false;

static INetworkListManager* g_nlmWatch = nullptr;
static IConnectionPoint* g_netCp = nullptr;
static DWORD g_netCookie = 0;
static IUnknown* g_netSink = nullptr;

static HANDLE g_videoProc = nullptr;
static HANDLE g_videoStdin = nullptr;
static std::map<std::wstring, std::wstring> g_activeVideos; // devicePath -> filePath
static int g_videoPauseFsSent = -1;

static HANDLE g_cfgWatchStop = nullptr;
static std::thread g_cfgWatchThread;
static std::vector<HWND> g_identifyWnds;
static HFONT g_idFontNum = nullptr, g_idFontId = nullptr, g_idFontSub = nullptr;

// ------------------------------------------------------------
// Logging
// ------------------------------------------------------------
static void WriteLog(const std::wstring& msg) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t prefix[64];
    swprintf_s(prefix, L"[%04d-%02d-%02d %02d:%02d:%02d.%03d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::string line = WideToUtf8(std::wstring(prefix) + msg + L"\r\n");

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(g_logPath.c_str(), GetFileExInfoStandard, &fad)) {
        uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        if (g_cfg.logMaxBytes > 0 && sz >= (uint64_t)g_cfg.logMaxBytes) {
            MoveFileExW(g_logPath.c_str(), (g_logPath + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }
    HANDLE fh = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(fh, line.data(), (DWORD)line.size(), &written, nullptr);
        CloseHandle(fh);
    }
}

static void TrimMemory() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

// ------------------------------------------------------------
// Config Load / Save
// ------------------------------------------------------------
static std::wstring ReadTextFile(const std::wstring& path) {
    HANDLE fh = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (fh == INVALID_HANDLE_VALUE) return L"";
    DWORD sz = GetFileSize(fh, nullptr);
    if (sz == INVALID_FILE_SIZE || sz > 4 * 1024 * 1024) { CloseHandle(fh); return L""; }
    std::string buf(sz, '\0');
    DWORD rd = 0;
    ReadFile(fh, &buf[0], sz, &rd, nullptr);
    CloseHandle(fh);
    buf.resize(rd);
    return Utf8ToWide(buf);
}

static std::string ReadBytesFile(const std::wstring& path) {
    HANDLE fh = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (fh == INVALID_HANDLE_VALUE) return "";
    DWORD sz = GetFileSize(fh, nullptr);
    if (sz == INVALID_FILE_SIZE || sz > 4 * 1024 * 1024) { CloseHandle(fh); return ""; }
    std::string buf(sz, '\0');
    DWORD rd = 0;
    ReadFile(fh, &buf[0], sz, &rd, nullptr);
    CloseHandle(fh);
    buf.resize(rd);
    return buf;
}

static void LoadConfig() {
    Config c;
    c.fallbackWallpaper = DefaultWindowsFallback();
    std::string raw = ReadBytesFile(g_configPath);
    if (!raw.empty()) {
        JVal root;
        JsonParser p(raw);
        if (p.parse(root) && root.type == JVal::Obj) {
            g_rawRoot = root;
            const JVal* wp = root.get(L"Wallpaper");
            if (wp && wp->type == JVal::Obj) {
                auto gb = [&](const wchar_t* k, bool def) { auto* x = wp->get(k); return (x && x->type == JVal::Bool) ? x->b : def; };
                auto gi = [&](const wchar_t* k, int def) { auto* x = wp->get(k); return (x && x->type == JVal::Num) ? (int)x->n : def; };
                auto gs = [&](const wchar_t* k, const std::wstring& def) { auto* x = wp->get(k); return (x && x->type == JVal::Str) ? x->s : def; };
                c.autoFallback = gb(L"AutoFallbackOnUntrustedNetwork", true);
                c.forceFallback = gb(L"ForceFallbackWallpaper", false);
                c.pauseAutoSwitching = gb(L"PauseAutoSwitching", false);
                c.pauseAnimatedOnFullscreen = gb(L"PauseAnimatedOnFullscreen", true);
                c.pauseAnimatedOnBattery = gb(L"PauseAnimatedOnBattery", true);
                c.enableHotkeys = gb(L"EnableHotkeys", false);
                c.syncLockScreen = gb(L"SyncLockScreen", false);
                c.showTrayIcon = gb(L"ShowTrayIcon", true);
                c.debounceMs = (std::max)(0, gi(L"DebounceMs", 150));
                c.logMaxBytes = (std::max)(65536, gi(L"LogMaxBytes", 1048576));
                c.fitMode = gs(L"FitMode", L"Fill");
                c.fallbackWallpaper = gs(L"FallbackWallpaper", c.fallbackWallpaper);
                c.lockScreenWallpaper = gs(L"LockScreenWallpaper", L"");
                c.mainWallpaper = gs(L"MainWallpaper", L"");
                c.secondaryWallpaper = gs(L"SecondaryWallpaper", L"");
                c.preferredPrimaryId = gs(L"PreferredPrimaryId", L"");

                auto loadArr = [&](const wchar_t* k) -> std::vector<JVal> {
                    const JVal* x = wp->get(k);
                    if (!x) return {};
                    if (x->type == JVal::Arr) return x->arr;
                    if (x->type == JVal::Obj || x->type == JVal::Str) return { *x };
                    return {};
                };
                for (const auto& s : loadArr(L"TrustedNetworks")) if (s.type == JVal::Str && !s.s.empty()) c.trustedNetworks.push_back(s.s);
                for (const auto& s : loadArr(L"KnownSecondaryIds")) if (s.type == JVal::Str && !s.s.empty()) c.knownSecondaryIds.insert(s.s);
                for (const auto& r : loadArr(L"TvMonitorRules")) {
                    if (r.type != JVal::Obj) continue;
                    auto* id = r.get(L"ShortId"); auto* w = r.get(L"Wallpaper"); auto* fm = r.get(L"FitMode");
                    if (id && id->type == JVal::Str && !id->s.empty()) {
                        c.tvRules.push_back({ id->s, (w && w->type == JVal::Str) ? w->s : L"", (fm && fm->type == JVal::Str) ? fm->s : L"" });
                    }
                }
                for (const auto& r : loadArr(L"ResolutionRules")) {
                    if (r.type != JVal::Obj) continue;
                    auto* rw = r.get(L"Width"); auto* rh = r.get(L"Height"); auto* w = r.get(L"Wallpaper");
                    if (rw && rh && rw->type == JVal::Num && rh->type == JVal::Num) {
                        c.resRules.push_back({ (int)rw->n, (int)rh->n, (w && w->type == JVal::Str) ? w->s : L"" });
                    }
                }
                for (const auto& r : loadArr(L"MainWallpaperPresets")) {
                    if (r.type != JVal::Obj) continue;
                    auto* lb = r.get(L"Label"); auto* w = r.get(L"Wallpaper");
                    if (lb && w && lb->type == JVal::Str && w->type == JVal::Str && !lb->s.empty() && !w->s.empty()) {
                        c.presets.push_back({ lb->s, w->s });
                    }
                }
                for (const auto& pr : loadArr(L"Profiles")) {
                    if (pr.type != JVal::Obj) continue;
                    auto* nm = pr.get(L"Name");
                    if (!nm || nm->type != JVal::Str || nm->s.empty()) continue;
                    SettingsProfile sp;
                    sp.name = nm->s;
                    auto ps = [&](const wchar_t* k, const std::wstring& def) { auto* x = pr.get(k); return (x && x->type == JVal::Str) ? x->s : def; };
                    sp.mainWallpaper = ps(L"MainWallpaper", L"");
                    sp.secondaryWallpaper = ps(L"SecondaryWallpaper", L"");
                    sp.preferredPrimaryId = ps(L"PreferredPrimaryId", L"");
                    sp.fitMode = ps(L"FitMode", L"Fill");
                    if (auto* tv = pr.get(L"TvMonitorRules"); tv && tv->type == JVal::Arr) {
                        for (const auto& tr : tv->arr) {
                            auto* id = tr.get(L"ShortId"); auto* wp2 = tr.get(L"Wallpaper"); auto* fm = tr.get(L"FitMode");
                            if (id && id->type == JVal::Str) {
                                sp.tvRules.push_back({ id->s, (wp2 && wp2->type == JVal::Str) ? wp2->s : L"", (fm && fm->type == JVal::Str) ? fm->s : L"" });
                            }
                        }
                    }
                    if (auto* rr = pr.get(L"ResolutionRules"); rr && rr->type == JVal::Arr) {
                        for (const auto& r2 : rr->arr) {
                            auto* rw = r2.get(L"Width"); auto* rh = r2.get(L"Height"); auto* wp2 = r2.get(L"Wallpaper");
                            if (rw && rh && rw->type == JVal::Num && rh->type == JVal::Num) {
                                sp.resRules.push_back({ (int)rw->n, (int)rh->n, (wp2 && wp2->type == JVal::Str) ? wp2->s : L"" });
                            }
                        }
                    }
                    c.profiles.push_back(std::move(sp));
                }
            }
        } else {
            WriteLog(L"WARNING: Invalid wallshift-config.json; using defaults.");
        }
    }
    g_cfg = std::move(c);
}

static void SaveConfigBool(const wchar_t* key, bool val) {
    if (g_rawRoot.type != JVal::Obj) g_rawRoot.type = JVal::Obj;
    JVal* wp = g_rawRoot.getMut(L"Wallpaper");
    if (!wp || wp->type != JVal::Obj) {
        JVal obj; obj.type = JVal::Obj;
        g_rawRoot.set(L"Wallpaper", obj);
        wp = g_rawRoot.getMut(L"Wallpaper");
    }
    JVal bv; bv.type = JVal::Bool; bv.b = val;
    wp->set(key, bv);

    std::string out;
    JsonSerialize(g_rawRoot, out, 0);
    out += "\n";
    std::wstring tmp = g_configPath + L".tmp";
    HANDLE fh = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(fh, out.data(), (DWORD)out.size(), &wr, nullptr);
        CloseHandle(fh);
        g_lastSelfSaveTick = GetTickCount64();
        MoveFileExW(tmp.c_str(), g_configPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

static void SaveConfigString(const wchar_t* key, const std::wstring& val) {
    if (g_rawRoot.type != JVal::Obj) g_rawRoot.type = JVal::Obj;
    JVal* wp = g_rawRoot.getMut(L"Wallpaper");
    if (!wp || wp->type != JVal::Obj) {
        JVal obj; obj.type = JVal::Obj;
        g_rawRoot.set(L"Wallpaper", obj);
        wp = g_rawRoot.getMut(L"Wallpaper");
    }
    JVal sv; sv.type = JVal::Str; sv.s = val;
    wp->set(key, sv);

    std::string out;
    JsonSerialize(g_rawRoot, out, 0);
    out += "\n";
    std::wstring tmp = g_configPath + L".tmp";
    HANDLE fh = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(fh, out.data(), (DWORD)out.size(), &wr, nullptr);
        CloseHandle(fh);
        g_lastSelfSaveTick = GetTickCount64();
        MoveFileExW(tmp.c_str(), g_configPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

// ------------------------------------------------------------
// Native Video Daemon Pipe (WallShiftVideo.exe)
// ------------------------------------------------------------
static bool EnsureVideoDaemon() {
    if (g_videoProc) {
        DWORD code = 0;
        if (GetExitCodeProcess(g_videoProc, &code) && code == STILL_ACTIVE) return true;
        CloseHandle(g_videoStdin); g_videoStdin = nullptr;
        CloseHandle(g_videoProc); g_videoProc = nullptr;
        g_videoPauseFsSent = -1;
    }
    if (!FileExistsW(g_videoExePath)) return false;

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = readEnd;
    si.hStdOutput = nullptr;
    si.hStdError = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + g_videoExePath + L"\"";
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, g_rootDir.c_str(), &si, &pi);
    CloseHandle(readEnd);
    if (!ok) { CloseHandle(writeEnd); return false; }
    CloseHandle(pi.hThread);
    g_videoProc = pi.hProcess;
    g_videoStdin = writeEnd;
    g_videoPauseFsSent = -1;
    return true;
}

static void SendVideoCmd(const std::wstring& line) {
    if (!g_videoStdin) return;
    std::string utf8 = WideToUtf8(line + L"\n");
    DWORD wr = 0;
    WriteFile(g_videoStdin, utf8.data(), (DWORD)utf8.size(), &wr, nullptr);
}

static void StopVideoDaemon() {
    if (g_videoProc) {
        SendVideoCmd(L"EXIT");
        if (WaitForSingleObject(g_videoProc, 1500) == WAIT_TIMEOUT) TerminateProcess(g_videoProc, 0);
        CloseHandle(g_videoStdin); g_videoStdin = nullptr;
        CloseHandle(g_videoProc); g_videoProc = nullptr;
    }
    g_activeVideos.clear();
    g_videoPauseFsSent = -1;
}

// ------------------------------------------------------------
// Monitor Enumeration & ID Disambiguation
// ------------------------------------------------------------
static std::wstring ExtractBaseId(const std::wstring& path) {
    std::wstring p = path;
    size_t pos = p.find(L"DISPLAY#");
    if (pos != std::wstring::npos) {
        size_t s = pos + 8;
        size_t e = p.find(L'#', s);
        if (e != std::wstring::npos) return p.substr(s, e - s);
    }
    pos = p.find(L"DISPLAY\\");
    if (pos != std::wstring::npos) {
        size_t s = pos + 8;
        size_t e = p.find(L'\\', s);
        if (e != std::wstring::npos) return p.substr(s, e - s);
    }
    return L"Unknown";
}

static std::wstring ExtractUid(const std::wstring& path) {
    size_t pos = path.find(L"UID");
    if (pos == std::wstring::npos) return L"";
    size_t e = pos + 3;
    while (e < path.size() && iswdigit(path[e])) ++e;
    return (e > pos + 3) ? path.substr(pos, e - pos) : L"";
}

static bool EnsureDesktopWallpaper() {
    if (g_dw) return true;
    HRESULT hr = CoCreateInstance(CLSID_WS_DesktopWallpaper, nullptr, CLSCTX_LOCAL_SERVER, __uuidof(IWallShiftDesktopWallpaper), (void**)&g_dw);
    return SUCCEEDED(hr) && g_dw != nullptr;
}

static std::vector<MonitorRec> GetMonitors() {
    std::vector<MonitorRec> out;
    if (!EnsureDesktopWallpaper()) return out;

    UINT count = 0;
    if (FAILED(g_dw->GetMonitorDevicePathCount(&count))) {
        g_dw->Release(); g_dw = nullptr;
        if (!EnsureDesktopWallpaper() || FAILED(g_dw->GetMonitorDevicePathCount(&count))) return out;
    }

    // Query live primary bounds via Win32
    RECT primBounds{};
    bool hasPrim = false;
    struct PState { RECT r; bool found; } ps{ {}, false };
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hMon, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(hMon, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY)) {
            auto* st = reinterpret_cast<PState*>(lp);
            st->r = mi.rcMonitor;
            st->found = true;
            return FALSE;
        }
        return TRUE;
    }, (LPARAM)&ps);
    hasPrim = ps.found;
    primBounds = ps.r;

    std::map<std::wstring, int> baseCounts;
    for (UINT i = 0; i < count; ++i) {
        LPWSTR rawId = nullptr;
        if (FAILED(g_dw->GetMonitorDevicePathAt(i, &rawId)) || !rawId) continue;
        MonitorRec m;
        m.devicePath = rawId;
        CoTaskMemFree(rawId);
        m.baseId = ExtractBaseId(m.devicePath);
        m.uid = ExtractUid(m.devicePath);
        RECT rc{};
        if (SUCCEEDED(g_dw->GetMonitorRECT(m.devicePath.c_str(), &rc)) && rc.right > rc.left && rc.bottom > rc.top) {
            m.bounds = rc;
            m.hasBounds = true;
            if (hasPrim && rc.left == primBounds.left && rc.top == primBounds.top && rc.right == primBounds.right && rc.bottom == primBounds.bottom) {
                m.isPrimary = true;
            }
        }
        baseCounts[m.baseId]++;
        out.push_back(std::move(m));
    }

    for (auto& m : out) {
        bool needUid = (baseCounts[m.baseId] > 1) || (m.baseId == L"Default_Monitor");
        m.shortId = (needUid && !m.uid.empty()) ? (m.baseId + L"_" + m.uid) : m.baseId;
    }
    return out;
}

// ------------------------------------------------------------
// Native Network Trust Check (INetworkListManager, physical adapters only)
// ------------------------------------------------------------
static bool IsVirtualAdapterDescription(const std::wstring& desc) {
    std::wstring low = ToLower(desc);
    static const wchar_t* tokens[] = {
        L"virtual", L"hyper-v", L"vethernet", L"tailscale", L"wireguard", L"wintun",
        L"docker", L"wsl", L"zerotier", L"vmware", L"virtualbox", L"tap-windows",
        L"tap adapter", L"vpn", L"loopback", L"spacedesk", L"npcap", L"bluetooth"
    };
    for (const wchar_t* tok : tokens) {
        if (low.find(tok) != std::wstring::npos) return true;
    }
    return false;
}

static std::set<std::wstring> GetPhysicalAdapterGuids() {
    std::set<std::wstring> out;
    ULONG sz = 16384;
    std::vector<BYTE> buf(sz);
    auto* addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(sz);
        addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &sz);
    }
    if (rc != NO_ERROR) return out;

    for (auto* a = addrs; a != nullptr; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        // Only physical Ethernet (6) or Wi-Fi (71)
        if (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211) continue;
        std::wstring desc = a->Description ? a->Description : L"";
        std::wstring fname = a->FriendlyName ? a->FriendlyName : L"";
        if (IsVirtualAdapterDescription(desc) || IsVirtualAdapterDescription(fname)) continue;
        if (a->AdapterName) {
            std::wstring g = ToLower(Utf8ToWide(a->AdapterName));
            out.insert(g);
        }
    }
    return out;
}

static void CheckNetworkTrust(bool& outFallback, std::wstring& outReason, std::wstring& outSummary, bool* outTransient = nullptr) {
    outFallback = true;
    outReason = L"Offline";
    outSummary = L"Offline";
    if (outTransient) *outTransient = false;

    INetworkListManager* nlm = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, __uuidof(INetworkListManager), (void**)&nlm);
    if (FAILED(hr) || !nlm) {
        outFallback = false;
        outReason = L"NetworkListManager unavailable";
        outSummary = L"unknown";
        return;
    }

    auto physicalGuids = GetPhysicalAdapterGuids();
    IEnumNetworks* en = nullptr;
    hr = nlm->GetNetworks(NLM_ENUM_NETWORK_CONNECTED, &en);
    if (FAILED(hr) || !en) { nlm->Release(); return; }

    int count = 0;
    bool anyNonPrivate = false;
    bool anyIdentifying = false;
    std::wstring reasons, details;
    INetwork* net = nullptr;
    ULONG fetched = 0;
    while (en->Next(1, &net, &fetched) == S_OK && fetched == 1) {
        // Skip networks bound exclusively to virtual/VPN/container adapters
        bool hasPhysical = physicalGuids.empty(); // fail-safe if GetAdaptersAddresses returned empty
        if (!physicalGuids.empty()) {
            IEnumNetworkConnections* conns = nullptr;
            if (SUCCEEDED(net->GetNetworkConnections(&conns)) && conns) {
                INetworkConnection* nc = nullptr;
                ULONG cf = 0;
                while (conns->Next(1, &nc, &cf) == S_OK && cf == 1) {
                    GUID aid{};
                    if (SUCCEEDED(nc->GetAdapterId(&aid))) {
                        wchar_t gbuf[64]{};
                        StringFromGUID2(aid, gbuf, 64);
                        if (physicalGuids.count(ToLower(gbuf))) hasPhysical = true;
                    }
                    nc->Release();
                }
                conns->Release();
            }
        }
        if (!hasPhysical) { net->Release(); continue; }

        ++count;
        BSTR bName = nullptr;
        net->GetName(&bName);
        std::wstring name = bName ? bName : L"Network";
        if (bName) SysFreeString(bName);
        std::wstring nameLow = ToLower(name);
        if (nameLow.empty() || nameLow.find(L"identifying") != std::wstring::npos || nameLow.find(L"unidentified") != std::wstring::npos) {
            anyIdentifying = true;
        }

        NLM_NETWORK_CATEGORY cat = NLM_NETWORK_CATEGORY_PUBLIC;
        net->GetCategory(&cat);
        bool allowlisted = false;
        for (const auto& t : g_cfg.trustedNetworks) {
            std::wstring tl = ToLower(t);
            if (!tl.empty() && nameLow == tl) {
                allowlisted = true;
                break;
            }
        }
        const wchar_t* catStr = allowlisted ? L"Trusted" :
            (cat == NLM_NETWORK_CATEGORY_PRIVATE) ? L"Private" :
            (cat == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED) ? L"Domain" : L"Public";
        if (!details.empty()) details += L", ";
        details += name + L"=" + catStr;
        if (cat == NLM_NETWORK_CATEGORY_PUBLIC && !allowlisted) {
            anyNonPrivate = true;
            if (!reasons.empty()) reasons += L"; ";
            reasons += L"Public network '" + name + L"'";
        }
        net->Release();
    }
    en->Release();
    nlm->Release();

    if (count == 0) {
        outFallback = true;
        outReason = L"No connected physical networks";
        outSummary = L"Offline";
        if (outTransient) *outTransient = true;
    } else {
        outFallback = anyNonPrivate;
        outReason = anyNonPrivate ? reasons : L"All physical networks trusted";
        outSummary = details;
        if (outTransient) *outTransient = anyIdentifying;
    }
}

class NetworkEventsSink final : public INetworkEvents {
    LONG m_refs = 1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(INetworkEvents)) {
            *ppv = static_cast<INetworkEvents*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG r = InterlockedDecrement(&m_refs);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE NetworkAdded(GUID) override {
        if (g_hwnd && !g_closing) PostMessageW(g_hwnd, WM_NETWORK_CHANGED, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE NetworkDeleted(GUID) override {
        if (g_hwnd && !g_closing) PostMessageW(g_hwnd, WM_NETWORK_CHANGED, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE NetworkConnectivityChanged(GUID, NLM_CONNECTIVITY) override {
        if (g_hwnd && !g_closing) PostMessageW(g_hwnd, WM_NETWORK_CHANGED, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE NetworkPropertyChanged(GUID, NLM_NETWORK_PROPERTY_CHANGE flags) override {
        if (g_hwnd && !g_closing && (flags & (NLM_NETWORK_PROPERTY_CHANGE_CATEGORY_VALUE | NLM_NETWORK_PROPERTY_CHANGE_NAME | NLM_NETWORK_PROPERTY_CHANGE_CONNECTION))) {
            PostMessageW(g_hwnd, WM_NETWORK_CHANGED, 0, 0);
        }
        return S_OK;
    }
};

static void StartNetworkWatch() {
    if (g_netCp) return;
    if (FAILED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, __uuidof(INetworkListManager), (void**)&g_nlmWatch)) || !g_nlmWatch) {
        g_nlmWatch = nullptr;
        return;
    }
    IConnectionPointContainer* cpc = nullptr;
    if (SUCCEEDED(g_nlmWatch->QueryInterface(__uuidof(IConnectionPointContainer), (void**)&cpc)) && cpc) {
        if (SUCCEEDED(cpc->FindConnectionPoint(__uuidof(INetworkEvents), &g_netCp)) && g_netCp) {
            NetworkEventsSink* sink = new NetworkEventsSink();
            if (SUCCEEDED(g_netCp->Advise(sink, &g_netCookie))) {
                g_netSink = sink;
            } else {
                sink->Release();
                g_netCp->Release();
                g_netCp = nullptr;
            }
        }
        cpc->Release();
    }
    if (!g_netCp && g_nlmWatch) {
        g_nlmWatch->Release();
        g_nlmWatch = nullptr;
    }
}

static void StopNetworkWatch() {
    if (g_netCp) {
        if (g_netCookie) { g_netCp->Unadvise(g_netCookie); g_netCookie = 0; }
        g_netCp->Release();
        g_netCp = nullptr;
    }
    if (g_netSink) { g_netSink->Release(); g_netSink = nullptr; }
    if (g_nlmWatch) { g_nlmWatch->Release(); g_nlmWatch = nullptr; }
}

static std::vector<SettingsNetworkItem> ListKnownNetworks() {
    std::vector<SettingsNetworkItem> out;
    std::set<std::wstring> seen;
    auto addNet = [&](const std::wstring& name, const std::wstring& status, const std::wstring& cat) {
        if (name.empty()) return;
        std::wstring low = ToLower(name);
        if (low.find(L"identifying") != std::wstring::npos || low.find(L"unidentified") != std::wstring::npos) return;
        if (seen.count(low)) return;
        seen.insert(low);
        out.push_back({ name, status, cat, false });
    };

    // 1. Connected physical networks (Private / Domain / Public)
    INetworkListManager* nlm = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, __uuidof(INetworkListManager), (void**)&nlm)) && nlm) {
        auto physicalGuids = GetPhysicalAdapterGuids();
        IEnumNetworks* en = nullptr;
        if (SUCCEEDED(nlm->GetNetworks(NLM_ENUM_NETWORK_CONNECTED, &en)) && en) {
            INetwork* net = nullptr;
            ULONG fetched = 0;
            while (en->Next(1, &net, &fetched) == S_OK && fetched == 1) {
                bool hasPhysical = physicalGuids.empty();
                if (!physicalGuids.empty()) {
                    IEnumNetworkConnections* conns = nullptr;
                    if (SUCCEEDED(net->GetNetworkConnections(&conns)) && conns) {
                        INetworkConnection* nc = nullptr;
                        ULONG cf = 0;
                        while (conns->Next(1, &nc, &cf) == S_OK && cf == 1) {
                            GUID aid{};
                            if (SUCCEEDED(nc->GetAdapterId(&aid))) {
                                wchar_t gbuf[64]{};
                                StringFromGUID2(aid, gbuf, 64);
                                if (physicalGuids.count(ToLower(gbuf))) hasPhysical = true;
                            }
                            nc->Release();
                        }
                        conns->Release();
                    }
                }
                if (hasPhysical) {
                    BSTR bName = nullptr;
                    net->GetName(&bName);
                    std::wstring name = bName ? bName : L"";
                    if (bName) SysFreeString(bName);
                    NLM_NETWORK_CATEGORY cat = NLM_NETWORK_CATEGORY_PUBLIC;
                    net->GetCategory(&cat);
                    const wchar_t* catStr = (cat == NLM_NETWORK_CATEGORY_PRIVATE) ? L"Private" :
                        (cat == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED) ? L"Domain" : L"Public";
                    addNet(name, L"Connected", catStr);
                }
                net->Release();
            }
            en->Release();
        }
        nlm->Release();
    }

    // 2. Nearby & Saved Wi-Fi SSIDs via native WLAN API
    DWORD negVer = 0;
    HANDLE hWlan = nullptr;
    if (WlanOpenHandle(2, nullptr, &negVer, &hWlan) == ERROR_SUCCESS && hWlan) {
        PWLAN_INTERFACE_INFO_LIST ifList = nullptr;
        if (WlanEnumInterfaces(hWlan, nullptr, &ifList) == ERROR_SUCCESS && ifList) {
            for (DWORD i = 0; i < ifList->dwNumberOfItems; ++i) {
                const GUID& guid = ifList->InterfaceInfo[i].InterfaceGuid;
                // Nearby Wi-Fi networks
                PWLAN_AVAILABLE_NETWORK_LIST avail = nullptr;
                if (WlanGetAvailableNetworkList(hWlan, &guid, 0, nullptr, &avail) == ERROR_SUCCESS && avail) {
                    for (DWORD j = 0; j < avail->dwNumberOfItems; ++j) {
                        const auto& n = avail->Network[j];
                        if (n.dot11Ssid.uSSIDLength == 0) continue;
                        std::string s(reinterpret_cast<const char*>(n.dot11Ssid.ucSSID), n.dot11Ssid.uSSIDLength);
                        std::wstring ws = Utf8ToWide(s);
                        addNet(ws, L"Nearby", n.bSecurityEnabled ? L"Saved" : L"Public");
                    }
                    WlanFreeMemory(avail);
                }
                // Saved Wi-Fi profiles
                PWLAN_PROFILE_INFO_LIST profs = nullptr;
                if (WlanGetProfileList(hWlan, &guid, nullptr, &profs) == ERROR_SUCCESS && profs) {
                    for (DWORD j = 0; j < profs->dwNumberOfItems; ++j) {
                        addNet(profs->ProfileInfo[j].strProfileName, L"Saved", L"Saved");
                    }
                    WlanFreeMemory(profs);
                }
            }
            WlanFreeMemory(ifList);
        }
        WlanCloseHandle(hWlan, nullptr);
    }

    return out;
}

// ------------------------------------------------------------
// Battery Power Check (#2) & Per-Monitor Fit Tile Renderer (#3)
// ------------------------------------------------------------
static bool IsOnBatteryPower() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return false;
    return (sps.ACLineStatus == 0) || (sps.SystemStatusFlag == 1);
}

static std::wstring RenderMonitorFitTile(const std::wstring& srcPath, const std::wstring& fitMode, const std::wstring& shortId, int tw, int th) {
    if (tw <= 0 || th <= 0 || !FileExistsW(srcPath) || IsAnimatedExt(srcPath)) return srcPath;
    std::wstring fm = ToLower(fitMode);
    if (fm.empty() || fm == L"default" || fm == L"span" || fm == ToLower(g_cfg.fitMode)) return srcPath;

    wchar_t la[MAX_PATH]{};
    std::wstring cacheDir = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)
        ? (std::wstring(la) + L"\\WallShift\\cache")
        : (g_rootDir + L"\\cache");
    CreateDirectoryW(cacheDir.c_str(), nullptr);
    std::wstring safeId = shortId;
    for (wchar_t& ch : safeId) {
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') ch = L'_';
    }
    std::wstring outPath = cacheDir + L"\\" + safeId + L"_" + fm + L"_" + std::to_wstring(tw) + L"x" + std::to_wstring(th) + L".png";

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || !factory) return srcPath;

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* encFrame = nullptr;
    bool ok = false;

    if (SUCCEEDED(factory->CreateDecoderFromFilename(srcPath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT sw = 0, sh = 0;
        if (SUCCEEDED(frame->GetSize(&sw, &sh)) && sw > 0 && sh > 0) {
            UINT dw = (UINT)tw, dh = (UINT)th;
            if (fm == L"fill") {
                double sc = (std::max)((double)tw / sw, (double)th / sh);
                dw = (std::max)(1u, (UINT)(sw * sc + 0.5));
                dh = (std::max)(1u, (UINT)(sh * sc + 0.5));
            } else if (fm == L"fit") {
                double sc = (std::min)((double)tw / sw, (double)th / sh);
                dw = (std::max)(1u, (UINT)(sw * sc + 0.5));
                dh = (std::max)(1u, (UINT)(sh * sc + 0.5));
            } else if (fm == L"center") {
                dw = sw; dh = sh;
            }
            if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(frame, dw, dh, WICBitmapInterpolationModeHighQualityCubic)) &&
                SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
                SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                // Clip source rect directly so Center mode on large images (e.g. 5K PNG) never allocates full RGBA.
                int ox = (tw - (int)dw) / 2;
                int oy = (th - (int)dh) / 2;
                int sx0 = (std::max)(0, -ox);
                int sy0 = (std::max)(0, -oy);
                int dx0 = (std::max)(0, ox);
                int dy0 = (std::max)(0, oy);
                int copyW = (std::min)((int)dw - sx0, tw - dx0);
                int copyH = (std::min)((int)dh - sy0, th - dy0);
                std::vector<BYTE> dstBuf((size_t)tw * th * 4);
                // Dark background #101219 in BGRA
                for (size_t i = 0; i < (size_t)tw * th; ++i) {
                    dstBuf[i * 4 + 0] = 25; dstBuf[i * 4 + 1] = 18; dstBuf[i * 4 + 2] = 16; dstBuf[i * 4 + 3] = 255;
                }
                bool copied = (copyW <= 0 || copyH <= 0);
                if (!copied) {
                    std::vector<BYTE> cropBuf((size_t)copyW * copyH * 4);
                    WICRect cropRect{ sx0, sy0, copyW, copyH };
                    if (SUCCEEDED(conv->CopyPixels(&cropRect, (UINT)copyW * 4, (UINT)cropBuf.size(), cropBuf.data()))) {
                        for (int y = 0; y < copyH; ++y) {
                            memcpy(&dstBuf[((size_t)(dy0 + y) * tw + dx0) * 4], &cropBuf[((size_t)y * copyW) * 4], (size_t)copyW * 4);
                        }
                        copied = true;
                    }
                }
                if (copied) {
                    if (SUCCEEDED(factory->CreateStream(&stream)) &&
                        SUCCEEDED(stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE)) &&
                        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
                        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
                        SUCCEEDED(encoder->CreateNewFrame(&encFrame, nullptr)) &&
                        SUCCEEDED(encFrame->Initialize(nullptr)) &&
                        SUCCEEDED(encFrame->SetSize((UINT)tw, (UINT)th))) {
                        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                        encFrame->SetPixelFormat(&fmt);
                        if (SUCCEEDED(encFrame->WritePixels((UINT)th, (UINT)tw * 4, (UINT)dstBuf.size(), dstBuf.data())) &&
                            SUCCEEDED(encFrame->Commit()) &&
                            SUCCEEDED(encoder->Commit())) {
                            ok = true;
                        }
                    }
                }
            }
        }
    }
    if (encFrame) encFrame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (conv) conv->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok ? outPath : srcPath;
}

// ------------------------------------------------------------
// Windows Lock Screen Sync (#7, pure WinRT ABI, non-blocking)
// ------------------------------------------------------------
static void SyncWindowsLockScreenAsync(const std::wstring& imagePath) {
    if (imagePath.empty() || !FileExistsW(imagePath) || IsAnimatedExt(imagePath)) return;
    std::thread([imagePath]() {
        HRESULT hrInit = RoInitialize(RO_INIT_MULTITHREADED);
        HSTRING hClsFile = nullptr, hClsLock = nullptr, hPath = nullptr;
        WindowsCreateString(L"Windows.Storage.StorageFile", (UINT32)wcslen(L"Windows.Storage.StorageFile"), &hClsFile);
        WindowsCreateString(L"Windows.System.UserProfile.LockScreen", (UINT32)wcslen(L"Windows.System.UserProfile.LockScreen"), &hClsLock);
        WindowsCreateString(imagePath.c_str(), (UINT32)imagePath.size(), &hPath);

        ABI::Windows::Storage::IStorageFileStatics* fileStatics = nullptr;
        ABI::Windows::System::UserProfile::ILockScreenStatics* lockStatics = nullptr;
        if (SUCCEEDED(RoGetActivationFactory(hClsFile, __uuidof(ABI::Windows::Storage::IStorageFileStatics), (void**)&fileStatics)) && fileStatics &&
            SUCCEEDED(RoGetActivationFactory(hClsLock, __uuidof(ABI::Windows::System::UserProfile::ILockScreenStatics), (void**)&lockStatics)) && lockStatics) {
            __FIAsyncOperation_1_Windows__CStorage__CStorageFile* opFile = nullptr;
            if (SUCCEEDED(fileStatics->GetFileFromPathAsync(hPath, &opFile)) && opFile) {
                IAsyncInfo* ai = nullptr;
                opFile->QueryInterface(__uuidof(IAsyncInfo), (void**)&ai);
                AsyncStatus st = AsyncStatus::Started;
                for (int i = 0; i < 60 && ai; ++i) {
                    ai->get_Status(&st);
                    if (st != AsyncStatus::Started) break;
                    Sleep(50);
                }
                if (st == AsyncStatus::Completed) {
                    ABI::Windows::Storage::IStorageFile* sf = nullptr;
                    if (SUCCEEDED(opFile->GetResults(&sf)) && sf) {
                        ABI::Windows::Foundation::IAsyncAction* act = nullptr;
                        if (SUCCEEDED(lockStatics->SetImageFileAsync(sf, &act)) && act) {
                            IAsyncInfo* ai2 = nullptr;
                            act->QueryInterface(__uuidof(IAsyncInfo), (void**)&ai2);
                            AsyncStatus st2 = AsyncStatus::Started;
                            for (int i = 0; i < 60 && ai2; ++i) {
                                ai2->get_Status(&st2);
                                if (st2 != AsyncStatus::Started) break;
                                Sleep(50);
                            }
                            if (ai2) ai2->Release();
                            act->Release();
                        }
                        sf->Release();
                    }
                }
                if (ai) ai->Release();
                opFile->Release();
            }
        }
        if (lockStatics) lockStatics->Release();
        if (fileStatics) fileStatics->Release();
        if (hPath) WindowsDeleteString(hPath);
        if (hClsLock) WindowsDeleteString(hClsLock);
        if (hClsFile) WindowsDeleteString(hClsFile);
        if (SUCCEEDED(hrInit)) RoUninitialize();
    }).detach();
}

// ------------------------------------------------------------
// Global Hotkeys (#4) & In-App Update Check (#8)
// ------------------------------------------------------------
static void SyncHotkeys() {
    if (!g_hwnd) return;
    if (g_hotkeysActive) {
        UnregisterHotKey(g_hwnd, HOTKEY_FALLBACK);
        UnregisterHotKey(g_hwnd, HOTKEY_ICONS);
        UnregisterHotKey(g_hwnd, HOTKEY_IDENTIFY);
        g_hotkeysActive = false;
    }
    if (g_cfg.enableHotkeys) {
        if (!RegisterHotKey(g_hwnd, HOTKEY_FALLBACK, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'F')) {
            WriteLog(L"WARNING: Could not register hotkey Ctrl+Alt+F (already in use by another app).");
        }
        if (!RegisterHotKey(g_hwnd, HOTKEY_ICONS, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H')) {
            WriteLog(L"WARNING: Could not register hotkey Ctrl+Alt+H (already in use by another app).");
        }
        if (!RegisterHotKey(g_hwnd, HOTKEY_IDENTIFY, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'I')) {
            WriteLog(L"WARNING: Could not register hotkey Ctrl+Alt+I (already in use by another app).");
        }
        g_hotkeysActive = true;
    }
}

static bool IsNewerVersion(const std::wstring& remote, const std::wstring& local) {
    auto parse = [](std::wstring v) -> std::vector<int> {
        if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v = v.substr(1);
        std::vector<int> parts;
        size_t pos = 0;
        while (pos < v.size()) {
            size_t dot = v.find(L'.', pos);
            std::wstring tok = (dot == std::wstring::npos) ? v.substr(pos) : v.substr(pos, dot - pos);
            parts.push_back(_wtoi(tok.c_str()));
            if (dot == std::wstring::npos) break;
            pos = dot + 1;
        }
        while (parts.size() < 3) parts.push_back(0);
        return parts;
    };
    auto r = parse(remote), l = parse(local);
    for (size_t i = 0; i < 3; ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    return false;
}

static void CheckForUpdatesAsync() {
    std::thread([]() {
        std::wstring latestTag;
        DWORD status = 0;
        HINTERNET hSess = WinHttpOpen(L"WallShift/2.3.2", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (hSess) {
            HINTERNET hConn = WinHttpConnect(hSess, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
            if (hConn) {
                HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", L"/repos/Maskuh/WallShift/releases/latest", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                if (hReq) {
                    DWORD timeout = 6000;
                    WinHttpSetTimeouts(hReq, timeout, timeout, timeout, timeout);
                    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                        WinHttpReceiveResponse(hReq, nullptr)) {
                        DWORD sz = sizeof(status);
                        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
                        if (status == 200) {
                            std::string body;
                            DWORD avail = 0;
                            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                                std::string chunk(avail, '\0');
                                DWORD read = 0;
                                if (WinHttpReadData(hReq, &chunk[0], avail, &read) && read > 0) {
                                    chunk.resize(read);
                                    body += chunk;
                                } else break;
                            }
                            JVal root;
                            JsonParser jp(body);
                            if (jp.parse(root) && root.type == JVal::Obj) {
                                if (auto* tn = root.get(L"tag_name"); tn && tn->type == JVal::Str) latestTag = tn->s;
                            }
                        }
                    }
                    WinHttpCloseHandle(hReq);
                }
                WinHttpCloseHandle(hConn);
            }
            WinHttpCloseHandle(hSess);
        }

        if (status == 200 && !latestTag.empty()) {
            if (IsNewerVersion(latestTag, WALLSHIFT_VERSION)) {
                std::wstring msg = L"WallShift " + latestTag + L" is available (you have v" + WALLSHIFT_VERSION + L").\n\nOpen the GitHub Releases page now?";
                if (MessageBoxW(nullptr, msg.c_str(), L"WallShift Update Available", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                    ShellExecuteW(nullptr, L"open", L"https://github.com/Maskuh/WallShift/releases/latest", nullptr, nullptr, SW_SHOWNORMAL);
                }
            } else {
                std::wstring msg = L"You're up to date! (v" + std::wstring(WALLSHIFT_VERSION) + L")";
                MessageBoxW(nullptr, msg.c_str(), L"WallShift Updates", MB_OK | MB_ICONINFORMATION);
            }
        } else {
            if (MessageBoxW(nullptr, L"Couldn't check automatically (private repository or offline).\n\nOpen the GitHub Releases page in your browser?", L"WallShift Updates", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                ShellExecuteW(nullptr, L"open", L"https://github.com/Maskuh/WallShift/releases", nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
    }).detach();
}

// ------------------------------------------------------------
// Desktop Icon Toggle (SHELLDLL_DefView)
// ------------------------------------------------------------
static HWND FindDesktopShellView() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman) {
        HWND dv = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        if (dv) return dv;
    }
    HWND found = nullptr;
    EnumWindows([](HWND top, LPARAM lp) -> BOOL {
        HWND dv = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
        if (dv) { *reinterpret_cast<HWND*>(lp) = dv; return FALSE; }
        return TRUE;
    }, (LPARAM)&found);
    return found;
}

static bool AreDesktopIconsVisible() {
    HWND dv = FindDesktopShellView();
    if (!dv) return true;
    HWND lv = FindWindowExW(dv, nullptr, L"SysListView32", L"FolderView");
    if (!lv) lv = FindWindowExW(dv, nullptr, L"SysListView32", nullptr);
    return lv ? (IsWindowVisible(lv) != FALSE) : true;
}

static void ToggleDesktopIcons() {
    HWND dv = FindDesktopShellView();
    if (dv) SendMessageW(dv, WM_COMMAND, 0x7402, 0);
}

// ------------------------------------------------------------
// Identify Monitors Overlay Pills
// ------------------------------------------------------------
struct IdentifyData { int index; std::wstring shortId, sub; };

static LRESULT CALLBACK IdentifyWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        auto* data = reinterpret_cast<IdentifyData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{}; GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(18, 20, 26));
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(99, 102, 241));
        HGDIOBJ oldPen = SelectObject(hdc, pen);
        HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, 1, 1, rc.right - 1, rc.bottom - 1);
        SelectObject(hdc, oldBr); SelectObject(hdc, oldPen); DeleteObject(pen);
        SetBkMode(hdc, TRANSPARENT);
        if (data) {
            std::wstring num = std::to_wstring(data->index);
            RECT r1{ 8, 8, rc.right - 8, 52 };
            SelectObject(hdc, g_idFontNum); SetTextColor(hdc, RGB(129, 140, 248));
            DrawTextW(hdc, num.c_str(), -1, &r1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT r2{ 8, 54, rc.right - 8, 82 };
            SelectObject(hdc, g_idFontId); SetTextColor(hdc, RGB(248, 250, 252));
            DrawTextW(hdc, data->shortId.c_str(), -1, &r2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT r3{ 8, 84, rc.right - 8, 108 };
            SelectObject(hdc, g_idFontSub); SetTextColor(hdc, RGB(148, 163, 184));
            DrawTextW(hdc, data->sub.c_str(), -1, &r3, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        auto* data = reinterpret_cast<IdentifyData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        delete data;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void CloseIdentifyOverlays() {
    for (HWND w : g_identifyWnds) DestroyWindow(w);
    g_identifyWnds.clear();
    KillTimer(g_hwnd, TIMER_IDENTIFY);
}

static void ShowIdentifyOverlays() {
    CloseIdentifyOverlays();
    if (!g_idFontNum) {
        g_idFontNum = CreateFontW(-34, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_idFontId  = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_idFontSub = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    auto mons = GetMonitors();
    int idx = 1;
    for (const auto& m : mons) {
        if (!m.hasBounds) continue;
        std::wstring sub = std::to_wstring(m.width()) + L"x" + std::to_wstring(m.height()) + (m.isPrimary ? L" \u00B7 Primary" : L"");
        auto* d = new IdentifyData{ idx++, m.shortId, sub };
        HWND ov = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
            IDENTIFY_CLASS, L"", WS_POPUP | WS_VISIBLE,
            m.bounds.left + 26, m.bounds.top + 26, 272, 118,
            nullptr, nullptr, g_hInst, nullptr
        );
        SetLayeredWindowAttributes(ov, 0, 238, LWA_ALPHA);
        SetWindowLongPtrW(ov, GWLP_USERDATA, (LONG_PTR)d);
        InvalidateRect(ov, nullptr, TRUE);
        g_identifyWnds.push_back(ov);
    }
    if (!g_identifyWnds.empty()) SetTimer(g_hwnd, TIMER_IDENTIFY, 2200, nullptr);
}

// ------------------------------------------------------------
// Wallpaper Rule Engine + Apply
// ------------------------------------------------------------
static void UpdateTrayTooltip() {
    if (!g_trayActive) return;
    std::wstring mode = g_cfg.forceFallback ? L"Fallback (manual)" : (g_lastUseFallback ? L"Fallback (auto)" : L"Normal");
    std::wstring tip = L"WallShift - " + mode;
    if (!g_lastUseFallback && !g_menuMonitors.empty()) {
        tip += L" (" + std::to_wstring(g_menuMonitors.size()) + (g_menuMonitors.size() == 1 ? L" monitor)" : L" monitors)");
    }
    if (tip.size() > 127) tip.resize(127);
    wcscpy_s(g_nid.szTip, tip.c_str());
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ApplyWallpapers(const std::wstring& reason, bool refreshNet, bool forceApply) {
    ULONGLONG t0 = GetTickCount64();
    if (!forceApply && g_cfg.pauseAutoSwitching) return;

    std::wstring fbPath = ResolveAssetPath(g_rootDir, g_cfg.fallbackWallpaper);
    if (!FileExistsW(fbPath)) fbPath = DefaultWindowsFallback();
    std::wstring fbStatic = IsAnimatedExt(fbPath) ? DefaultWindowsFallback() : fbPath;
    std::wstring animBackdrop = AnimatedBackdropPath(g_rootDir, fbStatic);

    std::wstring mainPath = ResolveAssetPath(g_rootDir, g_cfg.mainWallpaper);
    if (!FileExistsW(mainPath)) mainPath = fbPath;

    std::wstring secPath = ResolveAssetPath(g_rootDir, g_cfg.secondaryWallpaper);
    bool hasSec = !g_cfg.secondaryWallpaper.empty() && FileExistsW(secPath);
    if (!hasSec) secPath = fbPath;

    bool useFb = g_cfg.forceFallback;
    std::wstring fbReason = useFb ? L"Manual override" : L"";
    bool netTransient = false;
    if (!useFb && g_cfg.autoFallback) {
        if (refreshNet || g_lastNetSummary == L"unknown") {
            CheckNetworkTrust(g_lastNetFallback, fbReason, g_lastNetSummary, &netTransient);
            if (netTransient && g_hwnd) {
                if (g_netSettleAttempts < 15) {
                    ++g_netSettleAttempts;
                    SetTimer(g_hwnd, TIMER_NET_SETTLE, 1500, nullptr);
                }
            } else {
                g_netSettleAttempts = 0;
                if (g_hwnd) KillTimer(g_hwnd, TIMER_NET_SETTLE);
            }
        }
        useFb = g_lastNetFallback;
        if (useFb && fbReason.empty()) fbReason = L"Untrusted network";
    } else if (g_hwnd) {
        g_netSettleAttempts = 0;
        KillTimer(g_hwnd, TIMER_NET_SETTLE);
    }

    auto mons = GetMonitors();
    int activeCount = 0;
    for (const auto& m : mons) if (m.hasBounds) ++activeCount;
    if (!useFb && activeCount > 1 && GetSystemMetrics(SM_CMONITORS) == 1) {
        useFb = true;
        fbReason = L"Duplicate/Mirror mode";
    }

    auto matchRes = [&](const MonitorRec& m) -> std::wstring {
        if (!m.hasBounds) return L"";
        for (const auto& r : g_cfg.resRules) {
            if (m.width() == r.width && m.height() == r.height) {
                std::wstring p = ResolveAssetPath(g_rootDir, r.wallpaper);
                return FileExistsW(p) ? p : fbPath;
            }
        }
        return L"";
    };

    bool prefActive = false;
    if (!g_cfg.preferredPrimaryId.empty()) {
        for (const auto& m : mons) {
            if (m.hasBounds && (m.shortId == g_cfg.preferredPrimaryId || m.baseId == g_cfg.preferredPrimaryId) && matchRes(m).empty()) {
                prefActive = true;
                break;
            }
        }
    }

    std::map<std::wstring, std::wstring> assignments;
    std::map<std::wstring, std::wstring> fitOverrides;
    std::vector<std::wstring> skipped;
    bool hadUnbounded = false;
    g_menuMonitors.clear();

    if (useFb) {
        for (const auto& m : mons) {
            if (!m.hasBounds) continue;
            g_menuMonitors.push_back({ m.shortId + L" = " + GetFileNameW(fbStatic), m.shortId });
        }
    } else {
        for (const auto& m : mons) {
            if (!m.hasBounds) {
                hadUnbounded = true;
                skipped.push_back(m.shortId);
                continue;
            }
            std::wstring target;
            std::wstring ruleFit;
            // Specific per-monitor rules take priority over generic resolution rules.
            for (const auto& r : g_cfg.tvRules) {
                if (m.shortId == r.shortId) {
                    std::wstring p = ResolveAssetPath(g_rootDir, r.wallpaper);
                    target = FileExistsW(p) ? p : fbPath;
                    ruleFit = r.fitMode;
                    break;
                }
            }
            if (target.empty() && m.baseId != m.shortId) {
                for (const auto& r : g_cfg.tvRules) {
                    if (m.baseId == r.shortId) {
                        std::wstring p = ResolveAssetPath(g_rootDir, r.wallpaper);
                        target = FileExistsW(p) ? p : fbPath;
                        ruleFit = r.fitMode;
                        break;
                    }
                }
            }
            if (target.empty()) target = matchRes(m);
            if (target.empty() && m.hasBounds) {
                bool isKnownSec = g_cfg.knownSecondaryIds.count(m.shortId) || g_cfg.knownSecondaryIds.count(m.baseId);
                if (prefActive) {
                    if (m.shortId == g_cfg.preferredPrimaryId || m.baseId == g_cfg.preferredPrimaryId) target = mainPath;
                    else target = (hasSec || isKnownSec) ? secPath : fbPath;
                } else if (m.isPrimary) {
                    target = mainPath;
                } else {
                    target = (hasSec || isKnownSec) ? secPath : fbPath;
                }
            }
            if (target.empty()) {
                hadUnbounded = true;
                skipped.push_back(m.shortId);
                continue;
            }
            assignments[m.devicePath] = target;
            if (!ruleFit.empty() && ToLower(ruleFit) != L"default") fitOverrides[m.devicePath] = ruleFit;
            std::wstring label = m.shortId;
            if (m.hasBounds) label += L" (" + std::to_wstring(m.width()) + L"x" + std::to_wstring(m.height()) + L")";
            label += L" = " + GetFileNameW(target);
            g_menuMonitors.push_back({ label, m.shortId });
        }
    }

    bool pauseForBattery = g_cfg.pauseAnimatedOnBattery && IsOnBatteryPower();

    // Apply global desktop wallpaper fit mode (0=Center, 2=Stretch, 3=Fit, 4=Fill, 5=Span)
    std::wstring fm = ToLower(g_cfg.fitMode);
    int fitPos = (fm == L"center") ? 0 : (fm == L"stretch") ? 2 : (fm == L"fit") ? 3 : (fm == L"span") ? 5 : 4;
    if (g_dw && (forceApply || g_appliedFitPos != fitPos)) {
        g_dw->SetPosition(fitPos);
        g_appliedFitPos = fitPos;
    }

    std::wstring sig = useFb
        ? (L"FB|" + fbStatic + L"|" + fbReason)
        : (L"N|" + std::to_wstring(fitPos) + L"|" + (pauseForBattery ? L"B1|" : L"B0|"));
    if (!useFb) {
        for (const auto& kv : assignments) {
            sig += kv.first + L"=" + kv.second;
            auto fo = fitOverrides.find(kv.first);
            if (fo != fitOverrides.end()) sig += L"[" + fo->second + L"]";
            sig += L";";
        }
    }
    if (!forceApply && sig == g_lastSig) {
        if (hadUnbounded && g_settleAttempts < 5) {
            UINT delayMs = (g_settleAttempts == 0) ? 600 : (g_settleAttempts == 1 ? 1200 : 2000);
            ++g_settleAttempts;
            SetTimer(g_hwnd, TIMER_SETTLE, delayMs, nullptr);
        }
        return;
    }

    // Optional lock screen sync (#7 — custom image if chosen, else Fallback)
    std::wstring lockTarget = !g_cfg.lockScreenWallpaper.empty()
        ? ResolveAssetPath(g_rootDir, g_cfg.lockScreenWallpaper)
        : fbStatic;
    if (!FileExistsW(lockTarget)) lockTarget = fbStatic;
    if (g_cfg.syncLockScreen && !lockTarget.empty() && (forceApply || ToLower(lockTarget) != ToLower(g_lastLockSyncedPath))) {
        g_lastLockSyncedPath = lockTarget;
        SyncWindowsLockScreenAsync(lockTarget);
    }

    std::wstring notes;
    std::map<std::wstring, std::wstring> newApplyPaths;
    if (useFb) {
        StopVideoDaemon();
        if (g_dw) g_dw->SetWallpaper(nullptr, fbStatic.c_str());
        notes = L"ALL -> " + GetFileNameW(fbStatic) + L" (" + fbReason + L")";
    } else {
        // Stop videos for unassigned monitors
        for (auto it = g_activeVideos.begin(); it != g_activeVideos.end();) {
            if (!assignments.count(it->first)) {
                SendVideoCmd(L"STOP|" + it->first);
                it = g_activeVideos.erase(it);
            } else ++it;
        }
        for (const auto& m : mons) {
            auto it = assignments.find(m.devicePath);
            if (it == assignments.end()) continue;
            const std::wstring& target = it->second;
            auto fo = fitOverrides.find(m.devicePath);
            std::wstring applyKey = target + ((fo != fitOverrides.end()) ? (L"[" + ToLower(fo->second) + L"]") : L"");
            newApplyPaths[m.devicePath] = applyKey;
            bool same = !forceApply && !g_lastUseFallback && g_lastApplyPaths.count(m.devicePath) && g_lastApplyPaths[m.devicePath] == applyKey && !pauseForBattery;
            if (same) continue;

            if (IsVideoExt(target) && m.hasBounds && !pauseForBattery && EnsureVideoDaemon()) {
                if (!g_activeVideos.count(m.devicePath) && g_dw) g_dw->SetWallpaper(m.devicePath.c_str(), animBackdrop.c_str());
                wchar_t cmd[2560];
                swprintf_s(cmd, L"SET|%s|%d|%d|%d|%d|%s", m.devicePath.c_str(), m.bounds.left, m.bounds.top, m.width(), m.height(), target.c_str());
                SendVideoCmd(cmd);
                int fsFlag = g_cfg.pauseAnimatedOnFullscreen ? 1 : 0;
                if (g_videoPauseFsSent != fsFlag) {
                    SendVideoCmd(fsFlag ? L"PAUSEFS|1" : L"PAUSEFS|0");
                    g_videoPauseFsSent = fsFlag;
                }
                g_activeVideos[m.devicePath] = target;
                if (!notes.empty()) notes += L" | ";
                notes += m.shortId + L" -> " + GetFileNameW(target) + L" (video)";
            } else {
                if (g_activeVideos.count(m.devicePath)) {
                    SendVideoCmd(L"STOP|" + m.devicePath);
                    g_activeVideos.erase(m.devicePath);
                }
                std::wstring applyPath = IsAnimatedExt(target) ? animBackdrop : target;
                if (!IsAnimatedExt(target) && fo != fitOverrides.end() && m.hasBounds) {
                    applyPath = RenderMonitorFitTile(applyPath, fo->second, m.shortId, m.width(), m.height());
                }
                if (g_dw) g_dw->SetWallpaper(m.devicePath.c_str(), applyPath.c_str());
                if (!notes.empty()) notes += L" | ";
                notes += m.shortId + L" -> " + GetFileNameW(target) + ((IsAnimatedExt(target) && pauseForBattery) ? L" (battery pause)" : L"");
            }
        }
        if (g_activeVideos.empty()) StopVideoDaemon();
        if (!skipped.empty()) {
            if (!notes.empty()) notes += L" | ";
            notes += L"skipped: ";
            for (size_t k = 0; k < skipped.size(); ++k) { if (k) notes += L", "; notes += skipped[k]; }
        }
    }

    g_lastSig = (!useFb && assignments.empty() && hadUnbounded) ? L"" : sig;
    g_lastUseFallback = useFb;
    g_lastAssignments = assignments;
    g_lastApplyPaths = std::move(newApplyPaths);
    if (!hadUnbounded) {
        g_settleAttempts = 0;
        KillTimer(g_hwnd, TIMER_SETTLE);
    } else if (g_settleAttempts < 5) {
        UINT delayMs = (g_settleAttempts == 0) ? 600 : (g_settleAttempts == 1 ? 1200 : 2000);
        ++g_settleAttempts;
        SetTimer(g_hwnd, TIMER_SETTLE, delayMs, nullptr);
    }

    ULONGLONG ms = GetTickCount64() - t0;
    std::wstring mode = useFb ? L"Fallback" : L"Normal";
    WriteLog(reason + L" | " + mode + L" | " + notes + L" | net: " + g_lastNetSummary + L" | " + std::to_wstring(ms) + L" ms");
    UpdateTrayTooltip();
    SetTimer(g_hwnd, TIMER_TRIM, 1500, nullptr);
}

static void SaveFullSettings(const SettingsData& d) {
    if (g_rawRoot.type != JVal::Obj) g_rawRoot.type = JVal::Obj;
    JVal* wp = g_rawRoot.getMut(L"Wallpaper");
    if (!wp || wp->type != JVal::Obj) {
        JVal obj; obj.type = JVal::Obj;
        g_rawRoot.set(L"Wallpaper", obj);
        wp = g_rawRoot.getMut(L"Wallpaper");
    }
    auto setB = [&](const wchar_t* k, bool v) { JVal x; x.type = JVal::Bool; x.b = v; wp->set(k, x); };
    auto setI = [&](const wchar_t* k, int v)  { JVal x; x.type = JVal::Num;  x.n = (double)v; wp->set(k, x); };
    auto setS = [&](const wchar_t* k, const std::wstring& v) { JVal x; x.type = JVal::Str; x.s = v; wp->set(k, x); };

    setB(L"AutoFallbackOnUntrustedNetwork", d.autoFallback);
    setB(L"ForceFallbackWallpaper", d.forceFallback);
    setB(L"PauseAutoSwitching", d.pauseAutoSwitching);
    setB(L"PauseAnimatedOnFullscreen", d.pauseAnimatedOnFullscreen);
    setB(L"PauseAnimatedOnBattery", d.pauseAnimatedOnBattery);
    setB(L"EnableHotkeys", d.enableHotkeys);
    setB(L"SyncLockScreen", d.syncLockScreen);
    setB(L"ShowTrayIcon", d.showTrayIcon);
    setI(L"DebounceMs", d.debounceMs);
    setS(L"FitMode", d.fitMode);
    setS(L"FallbackWallpaper", d.fallbackWallpaper);
    setS(L"LockScreenWallpaper", d.lockScreenWallpaper);
    setS(L"MainWallpaper", d.mainWallpaper);
    setS(L"SecondaryWallpaper", d.secondaryWallpaper);
    setS(L"PreferredPrimaryId", d.preferredPrimaryId);

    // Always serialize list keys as JSON arrays [...]
    JVal trustArr; trustArr.type = JVal::Arr;
    for (const auto& s : d.trustedNetworks) { JVal x; x.type = JVal::Str; x.s = s; trustArr.arr.push_back(x); }
    wp->set(L"TrustedNetworks", trustArr);

    JVal secArr; secArr.type = JVal::Arr;
    for (const auto& s : g_cfg.knownSecondaryIds) { JVal x; x.type = JVal::Str; x.s = s; secArr.arr.push_back(x); }
    wp->set(L"KnownSecondaryIds", secArr);

    JVal tvArr; tvArr.type = JVal::Arr;
    for (const auto& r : d.tvRules) {
        JVal o; o.type = JVal::Obj;
        JVal a; a.type = JVal::Str; a.s = r.shortId; o.set(L"ShortId", a);
        JVal b; b.type = JVal::Str; b.s = r.wallpaper; o.set(L"Wallpaper", b);
        if (!r.fitMode.empty() && ToLower(r.fitMode) != L"default") {
            JVal fm; fm.type = JVal::Str; fm.s = r.fitMode; o.set(L"FitMode", fm);
        }
        tvArr.arr.push_back(o);
    }
    wp->set(L"TvMonitorRules", tvArr);

    JVal resArr; resArr.type = JVal::Arr;
    for (const auto& r : d.resRules) {
        JVal o; o.type = JVal::Obj;
        JVal wv; wv.type = JVal::Num; wv.n = r.width; o.set(L"Width", wv);
        JVal hv; hv.type = JVal::Num; hv.n = r.height; o.set(L"Height", hv);
        JVal p; p.type = JVal::Str; p.s = r.wallpaper; o.set(L"Wallpaper", p);
        JVal lb; lb.type = JVal::Str; lb.s = std::to_wstring(r.width) + L"x" + std::to_wstring(r.height); o.set(L"Label", lb);
        resArr.arr.push_back(o);
    }
    wp->set(L"ResolutionRules", resArr);

    JVal preArr; preArr.type = JVal::Arr;
    for (const auto& pr : d.presets) {
        JVal o; o.type = JVal::Obj;
        JVal a; a.type = JVal::Str; a.s = pr.label; o.set(L"Label", a);
        JVal b; b.type = JVal::Str; b.s = pr.wallpaper; o.set(L"Wallpaper", b);
        preArr.arr.push_back(o);
    }
    wp->set(L"MainWallpaperPresets", preArr);

    JVal profArr; profArr.type = JVal::Arr;
    for (const auto& pr : d.profiles) {
        JVal o; o.type = JVal::Obj;
        JVal n; n.type = JVal::Str; n.s = pr.name; o.set(L"Name", n);
        JVal m; m.type = JVal::Str; m.s = pr.mainWallpaper; o.set(L"MainWallpaper", m);
        JVal s; s.type = JVal::Str; s.s = pr.secondaryWallpaper; o.set(L"SecondaryWallpaper", s);
        JVal p; p.type = JVal::Str; p.s = pr.preferredPrimaryId; o.set(L"PreferredPrimaryId", p);
        JVal f; f.type = JVal::Str; f.s = pr.fitMode; o.set(L"FitMode", f);
        JVal tvA; tvA.type = JVal::Arr;
        for (const auto& r : pr.tvRules) {
            JVal ro; ro.type = JVal::Obj;
            JVal id; id.type = JVal::Str; id.s = r.shortId; ro.set(L"ShortId", id);
            JVal w;  w.type = JVal::Str;  w.s = r.wallpaper; ro.set(L"Wallpaper", w);
            if (!r.fitMode.empty() && ToLower(r.fitMode) != L"default") {
                JVal fm; fm.type = JVal::Str; fm.s = r.fitMode; ro.set(L"FitMode", fm);
            }
            tvA.arr.push_back(ro);
        }
        o.set(L"TvMonitorRules", tvA);
        JVal rrA; rrA.type = JVal::Arr;
        for (const auto& r : pr.resRules) {
            JVal ro; ro.type = JVal::Obj;
            JVal wv; wv.type = JVal::Num; wv.n = r.width; ro.set(L"Width", wv);
            JVal hv; hv.type = JVal::Num; hv.n = r.height; ro.set(L"Height", hv);
            JVal w;  w.type = JVal::Str;  w.s = r.wallpaper; ro.set(L"Wallpaper", w);
            rrA.arr.push_back(ro);
        }
        o.set(L"ResolutionRules", rrA);
        profArr.arr.push_back(o);
    }
    wp->set(L"Profiles", profArr);

    std::string out;
    JsonSerialize(g_rawRoot, out, 0);
    out += "\n";
    std::wstring tmp = g_configPath + L".tmp";
    HANDLE fh = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(fh, out.data(), (DWORD)out.size(), &wr, nullptr);
        CloseHandle(fh);
        g_lastSelfSaveTick = GetTickCount64();
        MoveFileExW(tmp.c_str(), g_configPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    LoadConfig();
}

static void OnConfigImportedCallback(const std::wstring& importedPath) {
    if (FileExistsW(importedPath)) {
        std::wstring tmp = g_configPath + L".tmp";
        if (CopyFileW(importedPath.c_str(), tmp.c_str(), FALSE)) {
            g_lastSelfSaveTick = GetTickCount64();
            MoveFileExW(tmp.c_str(), g_configPath.c_str(), MOVEFILE_REPLACE_EXISTING);
            LoadConfig();
            SyncHotkeys();
            WriteLog(L"Configuration imported from: " + importedPath);
            ApplyWallpapers(L"Config imported", true, true);
        }
    }
}

static void OnSettingsSavedCallback(const SettingsData& updated) {
    bool netChanged = (g_cfg.autoFallback != updated.autoFallback) || (g_cfg.trustedNetworks != updated.trustedNetworks);
    bool lockChanged = (g_cfg.syncLockScreen != updated.syncLockScreen) || (g_cfg.lockScreenWallpaper != updated.lockScreenWallpaper);
    SaveFullSettings(updated);
    SyncHotkeys();
    ApplyWallpapers(L"Settings auto-saved", netChanged, lockChanged);
    int activeCnt = (int)g_menuMonitors.size();
    std::wstring modeStr = g_cfg.forceFallback ? L"Fallback (manual)" : (g_lastUseFallback ? L"Fallback (auto)" : L"Normal");
    std::wstring status = modeStr + L"  \u00B7  " + g_lastNetSummary + L"  \u00B7  " + std::to_wstring(activeCnt) + (activeCnt == 1 ? L" monitor" : L" monitors") + (IsOnBatteryPower() ? L"  \u00B7  Battery" : L"");
    UpdateNativeSettingsStatus(status, g_lastUseFallback);
}

// ------------------------------------------------------------
// Instant native C++ Settings UI launcher (<30 ms, zero PowerShell!)
// ------------------------------------------------------------
static void LaunchSettingsUi() {
    LoadConfig();
    SettingsData init;
    init.autoFallback = g_cfg.autoFallback;
    init.forceFallback = g_cfg.forceFallback;
    init.pauseAutoSwitching = g_cfg.pauseAutoSwitching;
    init.pauseAnimatedOnFullscreen = g_cfg.pauseAnimatedOnFullscreen;
    init.pauseAnimatedOnBattery = g_cfg.pauseAnimatedOnBattery;
    init.enableHotkeys = g_cfg.enableHotkeys;
    init.syncLockScreen = g_cfg.syncLockScreen;
    init.showTrayIcon = g_cfg.showTrayIcon;
    init.debounceMs = g_cfg.debounceMs;
    init.fitMode = g_cfg.fitMode;
    init.fallbackWallpaper = g_cfg.fallbackWallpaper;
    init.lockScreenWallpaper = g_cfg.lockScreenWallpaper;
    init.mainWallpaper = g_cfg.mainWallpaper;
    init.secondaryWallpaper = g_cfg.secondaryWallpaper;
    init.preferredPrimaryId = g_cfg.preferredPrimaryId;
    init.trustedNetworks = g_cfg.trustedNetworks;
    for (const auto& r : g_cfg.tvRules) init.tvRules.push_back({ r.shortId, r.wallpaper, r.fitMode });
    for (const auto& r : g_cfg.resRules) init.resRules.push_back({ r.width, r.height, r.wallpaper });
    for (const auto& p : g_cfg.presets) init.presets.push_back({ p.label, p.wallpaper });
    init.profiles = g_cfg.profiles;

    std::vector<SettingsMonitorItem> items;
    auto mons = GetMonitors();
    int activeCnt = 0;
    for (const auto& m : mons) {
        if (!m.hasBounds || m.shortId.empty() || m.shortId == L"Unknown") continue;
        ++activeCnt;
        std::wstring lbl = m.shortId + L" (" + std::to_wstring(m.width()) + L"x" + std::to_wstring(m.height()) + (m.isPrimary ? L", Primary)" : L")");
        items.push_back({ m.shortId, lbl });
    }
    std::wstring modeStr = g_cfg.forceFallback ? L"Fallback (manual)" : (g_lastUseFallback ? L"Fallback (auto)" : L"Normal");
    init.statusFallback = g_lastUseFallback;
    init.statusText = modeStr + L"  \u00B7  " + g_lastNetSummary + L"  \u00B7  " + std::to_wstring(activeCnt) + (activeCnt == 1 ? L" monitor" : L" monitors") + (IsOnBatteryPower() ? L"  \u00B7  Battery" : L"");

    ShowNativeSettingsDialog(nullptr, g_hInst, g_rootDir, g_configPath, g_logPath, g_iconPath, items, init, ShowIdentifyOverlays, OnSettingsSavedCallback, OnConfigImportedCallback, ListKnownNetworks);
}

// ------------------------------------------------------------
// Tray Context Menu
// ------------------------------------------------------------
static void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    std::wstring mode = g_cfg.forceFallback ? L"Fallback (manual)" : (g_lastUseFallback ? L"Fallback (auto)" : L"Normal");
    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, (L"Status: " + mode).c_str());

    HMENU monSub = CreatePopupMenu();
    if (g_menuMonitors.empty()) {
        AppendMenuW(monSub, MF_STRING | MF_DISABLED | MF_GRAYED, 0, L"No active monitors");
    } else {
        for (size_t i = 0; i < g_menuMonitors.size() && i < 64; ++i) {
            AppendMenuW(monSub, MF_STRING, CMD_MONITOR_BASE + (UINT)i, EscapeMenuAmp(g_menuMonitors[i].first).c_str());
        }
        AppendMenuW(monSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(monSub, MF_STRING, CMD_IDENTIFY, L"Identify monitors");
    }
    std::wstring monTitle = L"Monitors (" + std::to_wstring(g_menuMonitors.size()) + L")";
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)monSub, monTitle.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING, CMD_SETTINGS, L"Settings...");
    SetMenuDefaultItem(menu, CMD_SETTINGS, FALSE);
    AppendMenuW(menu, MF_STRING, CMD_REFRESH, L"Refresh wallpapers now");
    AppendMenuW(menu, MF_STRING | (g_cfg.forceFallback ? MF_CHECKED : 0), CMD_TOGGLE_FALLBACK, L"Force fallback wallpaper");
    AppendMenuW(menu, MF_STRING | (g_cfg.pauseAutoSwitching ? MF_CHECKED : 0), CMD_TOGGLE_PAUSE, L"Pause auto-switching");
    AppendMenuW(menu, MF_STRING | (!AreDesktopIconsVisible() ? MF_CHECKED : 0), CMD_TOGGLE_ICONS, L"Hide desktop icons");

    // Main monitor wallpaper submenu
    HMENU wpSub = CreatePopupMenu();
    g_menuMainPaths.clear();
    std::wstring curMain = ToLower(ResolveAssetPath(g_rootDir, g_cfg.mainWallpaper));
    if (!g_cfg.presets.empty()) {
        for (size_t i = 0; i < g_cfg.presets.size() && i < 128; ++i) {
            std::wstring full = ResolveAssetPath(g_rootDir, g_cfg.presets[i].wallpaper);
            bool exists = FileExistsW(full);
            UINT flags = MF_STRING | (exists ? 0 : (MF_DISABLED | MF_GRAYED));
            if (exists && ToLower(full) == curMain) flags |= MF_CHECKED;
            AppendMenuW(wpSub, flags, CMD_MAINWP_BASE + (UINT)g_menuMainPaths.size(), EscapeMenuAmp(g_cfg.presets[i].label).c_str());
            g_menuMainPaths.push_back(full);
        }
    } else {
        std::wstring photosDir = g_rootDir + L"\\Photos";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW((photosDir + L"\\*").c_str(), &fd);
        std::vector<std::wstring> files;
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && IsWallpaperExt(fd.cFileName)) {
                    files.push_back(photosDir + L"\\" + fd.cFileName);
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
        std::sort(files.begin(), files.end(), [](const std::wstring& a, const std::wstring& b) { return ToLower(a) < ToLower(b); });
        if (files.empty()) {
            AppendMenuW(wpSub, MF_STRING | MF_DISABLED | MF_GRAYED, 0, L"No wallpapers in Photos\\ yet");
        } else {
            for (size_t i = 0; i < files.size() && i < 128; ++i) {
                UINT flags = MF_STRING | (ToLower(files[i]) == curMain ? MF_CHECKED : 0);
                AppendMenuW(wpSub, flags, CMD_MAINWP_BASE + (UINT)g_menuMainPaths.size(), EscapeMenuAmp(GetStemW(files[i])).c_str());
                g_menuMainPaths.push_back(files[i]);
            }
        }
    }
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)wpSub, L"Main monitor wallpaper");

    if (!g_cfg.profiles.empty()) {
        HMENU profSub = CreatePopupMenu();
        for (size_t i = 0; i < g_cfg.profiles.size() && i < 64; ++i) {
            AppendMenuW(profSub, MF_STRING, CMD_PROFILE_BASE + (UINT)i, EscapeMenuAmp(g_cfg.profiles[i].name).c_str());
        }
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)profSub, L"Profiles");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_UPDATES, L"Check for updates...");
    AppendMenuW(menu, MF_STRING, CMD_EXIT, L"Exit WallShift");

    POINT pt{}; GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd == CMD_SETTINGS) LaunchSettingsUi();
    else if (cmd == CMD_REFRESH) { LoadConfig(); ApplyWallpapers(L"Manual tray refresh", true, true); }
    else if (cmd == CMD_TOGGLE_FALLBACK) {
        g_cfg.forceFallback = !g_cfg.forceFallback;
        SaveConfigBool(L"ForceFallbackWallpaper", g_cfg.forceFallback);
        ApplyWallpapers(L"Tray fallback toggled", true, true);
    } else if (cmd == CMD_TOGGLE_PAUSE) {
        g_cfg.pauseAutoSwitching = !g_cfg.pauseAutoSwitching;
        SaveConfigBool(L"PauseAutoSwitching", g_cfg.pauseAutoSwitching);
        if (!g_cfg.pauseAutoSwitching) ApplyWallpapers(L"Auto-switching resumed", false, true);
        UpdateTrayTooltip();
    } else if (cmd == CMD_TOGGLE_ICONS) {
        ToggleDesktopIcons();
        WriteLog(std::wstring(L"Desktop icons ") + (AreDesktopIconsVisible() ? L"shown" : L"hidden") + L" from tray menu.");
    } else if (cmd == CMD_IDENTIFY) {
        ShowIdentifyOverlays();
    } else if (cmd == CMD_UPDATES) {
        CheckForUpdatesAsync();
    } else if (cmd == CMD_EXIT) {
        DestroyWindow(g_hwnd);
    } else if (cmd >= CMD_MONITOR_BASE && cmd < CMD_MONITOR_BASE + g_menuMonitors.size()) {
        std::wstring sid = g_menuMonitors[cmd - CMD_MONITOR_BASE].second;
        if (OpenClipboard(g_hwnd)) {
            EmptyClipboard();
            size_t bytes = (sid.size() + 1) * sizeof(wchar_t);
            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hg) {
                memcpy(GlobalLock(hg), sid.c_str(), bytes);
                GlobalUnlock(hg);
                SetClipboardData(CF_UNICODETEXT, hg);
            }
            CloseClipboard();
            WriteLog(L"Copied monitor ID: " + sid);
        }
    } else if (cmd >= CMD_MAINWP_BASE && cmd < CMD_MAINWP_BASE + g_menuMainPaths.size()) {
        std::wstring chosen = g_menuMainPaths[cmd - CMD_MAINWP_BASE];
        std::wstring rootPfx = g_rootDir + L"\\";
        std::wstring saved = (ToLower(chosen).find(ToLower(rootPfx)) == 0) ? chosen.substr(rootPfx.size()) : chosen;
        g_cfg.mainWallpaper = saved;
        SaveConfigString(L"MainWallpaper", saved);
        WriteLog(L"Main monitor wallpaper set from tray menu: " + saved);
        ApplyWallpapers(L"Main wallpaper changed from tray", false, true);
    } else if (cmd >= CMD_PROFILE_BASE && cmd < CMD_PROFILE_BASE + g_cfg.profiles.size()) {
        const auto& pr = g_cfg.profiles[cmd - CMD_PROFILE_BASE];
        SettingsData sd;
        sd.autoFallback = g_cfg.autoFallback;
        sd.forceFallback = g_cfg.forceFallback;
        sd.pauseAutoSwitching = g_cfg.pauseAutoSwitching;
        sd.pauseAnimatedOnFullscreen = g_cfg.pauseAnimatedOnFullscreen;
        sd.pauseAnimatedOnBattery = g_cfg.pauseAnimatedOnBattery;
        sd.enableHotkeys = g_cfg.enableHotkeys;
        sd.syncLockScreen = g_cfg.syncLockScreen;
        sd.showTrayIcon = g_cfg.showTrayIcon;
        sd.debounceMs = g_cfg.debounceMs;
        sd.trustedNetworks = g_cfg.trustedNetworks;
        sd.fallbackWallpaper = g_cfg.fallbackWallpaper;
        sd.lockScreenWallpaper = g_cfg.lockScreenWallpaper;
        sd.mainWallpaper = pr.mainWallpaper;
        sd.secondaryWallpaper = pr.secondaryWallpaper;
        sd.preferredPrimaryId = pr.preferredPrimaryId;
        sd.fitMode = pr.fitMode;
        for (const auto& r : pr.tvRules) sd.tvRules.push_back(r);
        for (const auto& r : pr.resRules) sd.resRules.push_back(r);
        for (const auto& p : g_cfg.presets) sd.presets.push_back({ p.label, p.wallpaper });
        sd.profiles = g_cfg.profiles;
        SaveFullSettings(sd);
        WriteLog(L"Switched to profile: " + pr.name);
        ApplyWallpapers(L"Profile: " + pr.name, false, true);
    }
}

static void QueueUpdate(const std::wstring& reason, bool refreshNet, bool forceApply, bool reloadCfg) {
    if (g_closing) return;
    g_pendingReason = reason;
    g_pendingRefreshNet = g_pendingRefreshNet || refreshNet;
    g_pendingForce = g_pendingForce || forceApply;
    g_pendingReload = g_pendingReload || reloadCfg;
    SetTimer(g_hwnd, TIMER_DEBOUNCE, (UINT)(std::max)(1, g_cfg.debounceMs), nullptr);
}

// ------------------------------------------------------------
// Background ReadDirectoryChangesW Config Watcher
// ------------------------------------------------------------
static void ConfigWatchThread() {
    HANDLE dir = CreateFileW(g_rootDir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (dir == INVALID_HANDLE_VALUE) return;

    BYTE buf[4096];
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE handles[2] = { g_cfgWatchStop, ov.hEvent };

    while (!g_closing) {
        ResetEvent(ov.hEvent);
        DWORD br = 0;
        if (!ReadDirectoryChangesW(dir, buf, sizeof(buf), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE, &br, &ov, nullptr)) {
            break;
        }
        DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0) { CancelIo(dir); break; }
        if (wait == WAIT_OBJECT_0 + 1 && GetOverlappedResult(dir, &ov, &br, FALSE) && br > 0) {
            BYTE* ptr = buf;
            while (true) {
                auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(ptr);
                std::wstring fn(info->FileName, info->FileNameLength / sizeof(wchar_t));
                if (ToLower(fn) == L"wallshift-config.json") {
                    PostMessageW(g_hwnd, WM_CONFIG_CHANGED, 0, 0);
                    break;
                }
                if (info->NextEntryOffset == 0) break;
                ptr += info->NextEntryOffset;
            }
        }
    }
    CloseHandle(ov.hEvent);
    CloseHandle(dir);
}

// ------------------------------------------------------------
// Main Window Procedure
// ------------------------------------------------------------
static bool IsDisplayBroadcast(LPARAM lp) {
    if (!lp) return false;
    auto* hdr = reinterpret_cast<DEV_BROADCAST_HDR*>(lp);
    if (hdr->dbch_devicetype != DBT_DEVTYP_DEVICEINTERFACE) return false;
    auto* di = reinterpret_cast<DEV_BROADCAST_DEVICEINTERFACE_W*>(lp);
    return IsEqualGUID(di->dbcc_classguid, GUID_DEVINTERFACE_MONITOR_WS) || IsEqualGUID(di->dbcc_classguid, GUID_DISPLAY_DEVICE_ARRIVAL_WS);
}

static void RegisterTrayIcon() {
    if (!g_cfg.showTrayIcon) return;
    g_nid = { sizeof(g_nid) };
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    HICON hIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(1));
    if (!hIcon) hIcon = (HICON)LoadImageW(nullptr, g_iconPath.c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
    g_nid.hIcon = hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"WallShift");
    g_trayActive = (Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_wmTaskbarCreated && g_wmTaskbarCreated != 0) {
        if (g_cfg.showTrayIcon) g_trayActive = (Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE);
        g_netSettleAttempts = 0;
        QueueUpdate(L"Explorer restarted", true, true, false);
        return 0;
    }
    switch (msg) {
    case WM_TRAY:
        if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP || lp == WM_CONTEXTMENU) ShowTrayMenu();
        else if (lp == WM_LBUTTONDBLCLK) LaunchSettingsUi();
        return 0;
    case WM_APP + 3:
        LaunchSettingsUi();
        return 0;
    case WM_CONFIG_CHANGED:
        if (g_lastSelfSaveTick != 0 && (GetTickCount64() - g_lastSelfSaveTick) < 500) return 0;
        QueueUpdate(L"Config file changed", true, false, true);
        return 0;
    case WM_NETWORK_CHANGED:
        QueueUpdate(L"Network changed", true, false, false);
        return 0;
    case WM_DISPLAYCHANGE:
        g_settleAttempts = 0;
        QueueUpdate(L"Display changed", false, false, false);
        return 0;
    case WM_DEVICECHANGE:
        if ((wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) && IsDisplayBroadcast(lp)) {
            g_settleAttempts = 0;
            QueueUpdate(wp == DBT_DEVICEARRIVAL ? L"Monitor/display connected" : L"Monitor/display disconnected", false, false, false);
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) {
            g_netSettleAttempts = 0;
            QueueUpdate(L"System resumed from sleep", true, false, false);
        } else if (wp == PBT_APMPOWERSTATUSCHANGE) {
            QueueUpdate(L"Power state changed", false, false, false);
        }
        return 0;
    case WM_HOTKEY:
        if (wp == HOTKEY_FALLBACK) {
            g_cfg.forceFallback = !g_cfg.forceFallback;
            SaveConfigBool(L"ForceFallbackWallpaper", g_cfg.forceFallback);
            ApplyWallpapers(L"Hotkey fallback toggled", true, true);
        } else if (wp == HOTKEY_ICONS) {
            ToggleDesktopIcons();
        } else if (wp == HOTKEY_IDENTIFY) {
            ShowIdentifyOverlays();
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_DEBOUNCE) {
            KillTimer(hwnd, TIMER_DEBOUNCE);
            if (g_pendingReload) LoadConfig();
            std::wstring r = g_pendingReason.empty() ? L"Event refresh" : g_pendingReason;
            bool rn = g_pendingRefreshNet, fa = g_pendingForce;
            g_pendingReason.clear(); g_pendingRefreshNet = false; g_pendingForce = false; g_pendingReload = false;
            ApplyWallpapers(r, rn, fa);
        } else if (wp == TIMER_SETTLE) {
            KillTimer(hwnd, TIMER_SETTLE);
            ApplyWallpapers(L"Display settle check", false, false);
        } else if (wp == TIMER_IDENTIFY) {
            CloseIdentifyOverlays();
        } else if (wp == TIMER_TRIM) {
            KillTimer(hwnd, TIMER_TRIM);
            TrimMemory();
        } else if (wp == TIMER_NET_SETTLE) {
            KillTimer(hwnd, TIMER_NET_SETTLE);
            ApplyWallpapers(L"Network settle check", true, false);
        }
        return 0;
    case WM_DESTROY:
        g_closing = true;
        if (g_hotkeysActive) {
            UnregisterHotKey(hwnd, HOTKEY_FALLBACK);
            UnregisterHotKey(hwnd, HOTKEY_ICONS);
            UnregisterHotKey(hwnd, HOTKEY_IDENTIFY);
            g_hotkeysActive = false;
        }
        StopNetworkWatch();
        CloseIdentifyOverlays();
        StopVideoDaemon();
        if (g_cfgWatchStop) SetEvent(g_cfgWatchStop);
        if (g_cfgWatchThread.joinable()) g_cfgWatchThread.join();
        if (g_notifyMon) { UnregisterDeviceNotification(g_notifyMon); g_notifyMon = nullptr; }
        if (g_notifyDisp) { UnregisterDeviceNotification(g_notifyDisp); g_notifyDisp = nullptr; }
        if (g_trayActive) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayActive = false; }
        if (g_idFontNum) DeleteObject(g_idFontNum);
        if (g_idFontId) DeleteObject(g_idFontId);
        if (g_idFontSub) DeleteObject(g_idFontSub);
        WriteLog(L"Native WallShift watcher stopped.");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmdLine, int) {
    g_hInst = hInst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    bool openSettingsArg = (cmdLine && wcsstr(cmdLine, L"--settings") != nullptr);
    g_mutex = CreateMutexW(nullptr, TRUE, MUTEX_NAME);
    if (!g_mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (g_mutex) CloseHandle(g_mutex);
        if (openSettingsArg) {
            HWND existing = FindWindowW(WND_CLASS, L"WallShift Watcher");
            if (existing) PostMessageW(existing, WM_APP + 3, 0, 0);
        }
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    g_rootDir = GetExeDir();
    g_configPath = g_rootDir + L"\\wallshift-config.json";
    g_logPath = g_rootDir + L"\\WallShift.log";
    g_iconPath = FileExistsW(g_rootDir + L"\\Photos\\WallShift.ico") ? (g_rootDir + L"\\Photos\\WallShift.ico") : (g_rootDir + L"\\assets\\WallShift.ico");
    g_videoExePath = g_rootDir + L"\\WallShiftVideo.exe";

    // Fallback log directory if install folder is read-only
    HANDLE probe = CreateFileW((g_rootDir + L"\\.ws_probe").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (probe != INVALID_HANDLE_VALUE) {
        CloseHandle(probe);
        DeleteFileW((g_rootDir + L"\\.ws_probe").c_str());
    } else {
        wchar_t la[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) {
            std::wstring ld = std::wstring(la) + L"\\WallShift";
            CreateDirectoryW(ld.c_str(), nullptr);
            g_logPath = ld + L"\\WallShift.log";
        }
    }

    LoadConfig();
    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.hInstance = hInst; wc.lpfnWndProc = WndProc; wc.lpszClassName = WND_CLASS;
    RegisterClassExW(&wc);

    WNDCLASSEXW ic{ sizeof(ic) };
    ic.hInstance = hInst; ic.lpfnWndProc = IdentifyWndProc; ic.lpszClassName = IDENTIFY_CLASS;
    RegisterClassExW(&ic);

    g_hwnd = CreateWindowExW(0, WND_CLASS, L"WallShift Watcher", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
    dbi.dbcc_size = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid = GUID_DEVINTERFACE_MONITOR_WS;
    g_notifyMon = RegisterDeviceNotificationW(g_hwnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
    dbi.dbcc_classguid = GUID_DISPLAY_DEVICE_ARRIVAL_WS;
    g_notifyDisp = RegisterDeviceNotificationW(g_hwnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);

    RegisterTrayIcon();
    StartNetworkWatch();
    SyncHotkeys();
    g_cfgWatchStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_cfgWatchThread = std::thread(ConfigWatchThread);

    WriteLog(L"Native WallShift watcher started (debounce: " + std::to_wstring(g_cfg.debounceMs) + L" ms).");
    ApplyWallpapers(L"Startup", true, true);
    if (openSettingsArg) LaunchSettingsUi();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_cfgWatchStop) { CloseHandle(g_cfgWatchStop); g_cfgWatchStop = nullptr; }
    if (g_dw) { g_dw->Release(); g_dw = nullptr; }
    CoUninitialize();
    if (g_mutex) { ReleaseMutex(g_mutex); CloseHandle(g_mutex); g_mutex = nullptr; }
    return 0;
}
