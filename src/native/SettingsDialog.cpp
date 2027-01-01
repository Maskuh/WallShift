// ============================================================
// SettingsDialog.cpp
// Pure native Win32 C++17 dark 3-tab Settings dialog for WallShift.
// Uses WIC (windowscodecs.lib) for fast scaled thumbnails (<5 ms even on 16 MP PNGs).
// Fully custom-painted dark controls (inputs, combos, checkboxes, tabs, buttons, listviews).
// Zero PowerShell, zero .NET, zero WPF — opens in <30 ms.
// ============================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include "SettingsDialog.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <wincodec.h>

#include <algorithm>
#include <cwchar>
#include <unordered_map>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

// Brand palette (matches Linux GTK3 dark theme)
static const COLORREF CLR_BG_MAIN    = RGB(17, 19, 25);     // #111319
static const COLORREF CLR_BG_PANEL   = RGB(25, 28, 37);     // #191c25
static const COLORREF CLR_BG_INPUT   = RGB(35, 39, 51);     // #232733
static const COLORREF CLR_BG_HOVER   = RGB(47, 53, 68);     // #2f3544
static const COLORREF CLR_BG_PRESS   = RGB(56, 63, 82);     // #383f52
static const COLORREF CLR_BORDER     = RGB(54, 61, 78);     // #363d4e
static const COLORREF CLR_BORDER_HI  = RGB(78, 88, 112);    // #4e5870
static const COLORREF CLR_DIVIDER    = RGB(42, 47, 61);     // #2a2f3d
static const COLORREF CLR_TEXT       = RGB(241, 245, 249);  // #f1f5f9
static const COLORREF CLR_MUTED      = RGB(148, 163, 184);  // #94a3b8
static const COLORREF CLR_ACCENT     = RGB(99, 102, 241);   // #6366f1
static const COLORREF CLR_ACCENT_HI  = RGB(120, 123, 248);  // #787bf8
static const COLORREF CLR_ACCENT_DN  = RGB(82, 85, 214);    // #5255d6
static const COLORREF CLR_DANGER_TXT = RGB(248, 113, 113);  // #f87171
static const COLORREF CLR_PREV_BG    = RGB(13, 15, 21);     // #0d0f15
static const COLORREF CLR_HEADER_BG  = RGB(30, 34, 45);     // #1e222d

static const wchar_t* SETTINGS_CLASS = L"WallShiftNativeSettingsWnd";
static const wchar_t* PANEL_CLASS    = L"WallShiftSettingsPanel";

enum CtrlId {
    ID_TAB1 = 101, ID_TAB2 = 102, ID_TAB3 = 103, ID_TAB4 = 104,
    ID_MAIN_EDIT = 201, ID_MAIN_BROWSE = 202, ID_MAIN_THUMB = 203,
    ID_SEC_EDIT = 204, ID_SEC_BROWSE = 205, ID_SEC_THUMB = 206,
    ID_PREF_COMBO = 207, ID_IDENTIFY = 208,
    ID_RULES_LV = 209, ID_RULE_ID = 210, ID_RULE_WP = 211, ID_RULE_BR = 212, ID_RULE_ADD = 213, ID_RULE_DEL = 214, ID_RULE_FIT = 215,
    ID_PRE_LV = 301, ID_PRE_LBL = 302, ID_PRE_WP = 303, ID_PRE_BR = 304, ID_PRE_ADD = 305, ID_PRE_DEL = 306,
    ID_RES_LV = 307, ID_RES_W = 308, ID_RES_H = 309, ID_RES_WP = 310, ID_RES_BR = 311, ID_RES_ADD = 312, ID_RES_DEL = 313,
    ID_CHK_AUTOFB = 401, ID_FB_COMBO = 402, ID_FB_BROWSE = 403, ID_FB_THUMB = 404,
    ID_CHK_FORCEFB = 405, ID_CHK_PAUSE = 406, ID_CHK_PAUSEFS = 407, ID_CHK_TRAY = 408, ID_DEBOUNCE = 409,
    ID_FIT_COMBO = 410, ID_CHK_BATT = 411, ID_CHK_HOTKEYS = 412,
    ID_PROF_COMBO = 413, ID_PROF_SAVE = 414, ID_PROF_DEL = 415,
    ID_CHK_LOCKSYNC = 416, ID_LOCK_EDIT = 417, ID_LOCK_BROWSE = 418,
    ID_NET_LV = 450, ID_NET_REFRESH = 451, ID_NET_EDIT = 452, ID_NET_TRUST = 453, ID_NET_UNTRUST = 454,
    ID_BTN_FOLDER = 501, ID_BTN_LOG = 502, ID_BTN_EXPORT = 503, ID_BTN_IMPORT = 504, ID_BTN_CANCEL = 505, ID_BTN_SAVE = 506,
    ID_LBL_STATUS = 998, ID_LBL_MUTED = 999,
};

struct FrameRect {
    RECT rc;
    HWND target;
    bool isListView;
};

struct State {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    std::wstring rootDir, configPath, logPath, iconPath;
    std::vector<SettingsMonitorItem> monitors;
    SettingsData data;
    void (*onIdentify)() = nullptr;
    void (*onSave)(const SettingsData&) = nullptr;
    void (*onImported)(const std::wstring&) = nullptr;
    std::vector<SettingsNetworkItem> (*onListNetworks)() = nullptr;

    int activeTab = 0;
    HFONT fMain = nullptr, fBold = nullptr, fTitle = nullptr, fSub = nullptr;
    HBRUSH brMain = nullptr, brPanel = nullptr, brInput = nullptr, brPrev = nullptr;

    HWND tab1Btn = nullptr, tab2Btn = nullptr, tab3Btn = nullptr, tab4Btn = nullptr;
    HWND tabPanels[4]{};
    std::vector<FrameRect> panelFrames[4];
    std::vector<int> panelDividers[4];

    HWND edMain = nullptr, thumbMain = nullptr;
    HWND edSec = nullptr, thumbSec = nullptr;
    HWND cbPref = nullptr, cbFit = nullptr;
    HWND lvRules = nullptr, cbRuleId = nullptr, edRuleWp = nullptr, cbRuleFit = nullptr;

    HWND lvPre = nullptr, edPreLbl = nullptr, edPreWp = nullptr;
    HWND lvRes = nullptr, edResW = nullptr, edResH = nullptr, edResWp = nullptr;

    HWND cbFb = nullptr, thumbFb = nullptr;
    HWND chkForceFb = nullptr, chkPause = nullptr, chkPauseFs = nullptr, chkBatt = nullptr, chkTray = nullptr;
    HWND chkHotkeys = nullptr, chkLockSync = nullptr, edLockWp = nullptr, edDebounce = nullptr;
    HWND cbProfile = nullptr;

    HWND chkAutoFb = nullptr, lvNets = nullptr, edNetName = nullptr;
    std::vector<std::wstring> trustedList;
    std::vector<SettingsNetworkItem> netItems;

    HBITMAP bmpMain = nullptr, bmpSec = nullptr, bmpFb = nullptr;
    bool vidMain = false, vidSec = false, vidFb = false;
    std::vector<std::wstring> rawRuleIds;
    std::unordered_map<HWND, bool> hoverMap;
    bool initializing = true;
    bool pendingSave = false;
    std::wstring baseStatus;
};

static const UINT_PTR TIMER_AUTOSAVE = 7;
static const UINT_PTR TIMER_STATUS_RESET = 8;

static State* g_st = nullptr;

// ------------------------------------------------------------
// Helpers
// ------------------------------------------------------------
static std::wstring ToLow(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

static bool IsFile(const std::wstring& p) {
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool IsVideoFile(const std::wstring& p) {
    size_t d = p.find_last_of(L'.');
    if (d == std::wstring::npos) return false;
    std::wstring ext = ToLow(p.substr(d));
    return ext == L".mp4" || ext == L".mov" || ext == L".wmv" || ext == L".m4v";
}

static std::wstring ResolvePath(const std::wstring& root, const std::wstring& raw) {
    if (raw.empty()) return L"";
    wchar_t buf[2048]{};
    DWORD n = ExpandEnvironmentStringsW(raw.c_str(), buf, 2048);
    std::wstring exp = (n > 0 && n < 2048) ? std::wstring(buf) : raw;
    return PathIsRelativeW(exp.c_str()) ? (root + L"\\" + exp) : exp;
}

static std::wstring MakeRelative(const std::wstring& root, const std::wstring& full) {
    if (full.empty()) return L"";
    std::wstring pfx = root;
    if (!pfx.empty() && pfx.back() != L'\\' && pfx.back() != L'/') pfx += L'\\';
    if (ToLow(full).find(ToLow(pfx)) == 0) return full.substr(pfx.size());
    return full;
}

static std::wstring GetText(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring out(len + 1, L'\0');
    GetWindowTextW(h, &out[0], len + 1);
    out.resize(len);
    while (!out.empty() && (out.back() == L' ' || out.back() == L'\t')) out.pop_back();
    size_t s = 0;
    while (s < out.size() && (out[s] == L' ' || out[s] == L'\t')) ++s;
    return out.substr(s);
}

static std::wstring StripMonitorLabel(const std::wstring& label) {
    size_t p = label.find(L" (");
    return (p == std::wstring::npos) ? label : label.substr(0, p);
}

static void FillRoundRect(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = borderW > 0 ? CreatePen(PS_SOLID, borderW, border) : (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    if (borderW > 0) DeleteObject(pen);
}

static void DrawChevron(HDC hdc, int cx, int cy, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ op = SelectObject(hdc, pen);
    // Clean V chevron (two passes for subtle thickness)
    MoveToEx(hdc, cx - 4, cy - 2, nullptr);
    LineTo(hdc, cx, cy + 2);
    LineTo(hdc, cx + 5, cy - 3);
    MoveToEx(hdc, cx - 4, cy - 1, nullptr);
    LineTo(hdc, cx, cy + 3);
    LineTo(hdc, cx + 5, cy - 2);
    SelectObject(hdc, op);
    DeleteObject(pen);
}

static void DrawCheckmark(HDC hdc, int x, int y, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ op = SelectObject(hdc, pen);
    MoveToEx(hdc, x + 3, y + 8, nullptr);
    LineTo(hdc, x + 6, y + 11);
    LineTo(hdc, x + 12, y + 4);
    SelectObject(hdc, op);
    DeleteObject(pen);
}

// ------------------------------------------------------------
// File Browsing & WIC Cover-Fit Thumbnails
// ------------------------------------------------------------
static std::wstring BrowseWallpaper(HWND owner, const std::wstring& root, const std::wstring& current) {
    wchar_t file[MAX_PATH * 2]{};
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Wallpapers & Videos\0*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.mp4;*.mov;*.wmv;*.m4v\0Images\0*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif\0Videos\0*.mp4;*.mov;*.wmv;*.m4v\0All Files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"Select Wallpaper Image or Video";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring initDir = root + L"\\Photos";
    std::wstring curFull = ResolvePath(root, current);
    if (IsFile(curFull)) {
        size_t sl = curFull.find_last_of(L"\\/");
        if (sl != std::wstring::npos) initDir = curFull.substr(0, sl);
    } else if (!PathFileExistsW(initDir.c_str())) {
        initDir = L"C:\\Windows\\Web\\Wallpaper";
    }
    ofn.lpstrInitialDir = initDir.c_str();
    if (GetOpenFileNameW(&ofn)) return std::wstring(file);
    return L"";
}

static void CollectWindowsWallpapers(const std::wstring& dir, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        std::wstring full = dir + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            CollectWindowsWallpapers(full, out);
        } else {
            size_t d = name.find_last_of(L'.');
            if (d != std::wstring::npos) {
                std::wstring ext = ToLow(name.substr(d));
                if (ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".bmp") out.push_back(full);
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// Fast WIC thumbnail loader (aspect-preserving, decodes straight to target size!)
static HBITMAP LoadWicThumbnail(const std::wstring& path, int targetW, int targetH) {
    if (!IsFile(path) || IsVideoFile(path)) return nullptr;
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || !factory) return nullptr;

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    HBITMAP hBmp = nullptr;

    if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT sw = 0, sh = 0;
        if (SUCCEEDED(frame->GetSize(&sw, &sh)) && sw > 0 && sh > 0) {
            // Cover-fit scale so preview fills its rounded frame cleanly without awkward dark bars
            double scale = (std::max)((double)targetW / (double)sw, (double)targetH / (double)sh);
            UINT dw = (std::max)(1u, (UINT)(sw * scale + 0.5));
            UINT dh = (std::max)(1u, (UINT)(sh * scale + 0.5));

            if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(frame, dw, dh, WICBitmapInterpolationModeHighQualityCubic)) &&
                SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
                SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = (LONG)dw;
                bi.bmiHeader.biHeight = -(LONG)dh;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                void* bits = nullptr;
                HDC hdc = GetDC(nullptr);
                hBmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                ReleaseDC(nullptr, hdc);
                if (hBmp && bits) {
                    if (FAILED(conv->CopyPixels(nullptr, dw * 4, dw * dh * 4, (BYTE*)bits))) {
                        DeleteObject(hBmp);
                        hBmp = nullptr;
                    }
                }
            }
        }
    }
    if (conv) conv->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return hBmp;
}

static void RefreshThumb(State* s, HWND box, HBITMAP& bmp, bool& isVid, const std::wstring& raw, int w, int h) {
    if (bmp) { DeleteObject(bmp); bmp = nullptr; }
    std::wstring full = ResolvePath(s->rootDir, raw);
    isVid = IsVideoFile(full);
    if (!isVid && IsFile(full)) bmp = LoadWicThumbnail(full, w, h);
    InvalidateRect(box, nullptr, TRUE);
}

static void PaintThumb(HDC hdc, RECT rc, HBITMAP bmp, bool isVid, HFONT font) {
    // Paint outer panel bg first so rounded corners blend seamlessly
    HBRUSH pbg = CreateSolidBrush(CLR_BG_PANEL);
    FillRect(hdc, &rc, pbg);
    DeleteObject(pbg);

    int rw = rc.right - rc.left;
    int rh = rc.bottom - rc.top;
    HRGN rgn = CreateRoundRectRgn(rc.left + 1, rc.top + 1, rc.right, rc.bottom, 8, 8);
    SelectClipRgn(hdc, rgn);

    HBRUSH bg = CreateSolidBrush(CLR_PREV_BG);
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    if (isVid) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, CLR_MUTED);
        SelectObject(hdc, font);
        DrawTextW(hdc, rw > 120 ? L"Video plays on desktop" : L"Video", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (bmp) {
        BITMAP bm{};
        GetObjectW(bmp, sizeof(bm), &bm);
        int sx = (std::max)(0L, (bm.bmWidth - rw) / 2);
        int sy = (std::max)(0L, (bm.bmHeight - rh) / 2);
        HDC mem = CreateCompatibleDC(hdc);
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(hdc, rc.left, rc.top, rw, rh, mem, sx, sy, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
    } else {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, CLR_MUTED);
        SelectObject(hdc, font);
        DrawTextW(hdc, rw > 120 ? L"No preview" : L"\u2014", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectClipRgn(hdc, nullptr);
    DeleteObject(rgn);

    HPEN pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
    HGDIOBJ op = SelectObject(hdc, pen), ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 8, 8);
    SelectObject(hdc, ob); SelectObject(hdc, op); DeleteObject(pen);
}

// ------------------------------------------------------------
// Custom Subclasses (Hover Buttons, Dark CheckBoxes, Dark ComboBoxes, Focus Repaint)
// ------------------------------------------------------------
static LRESULT CALLBACK HoverBtnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    State* s = g_st;
    if (s) {
        if (msg == WM_MOUSEMOVE) {
            if (!s->hoverMap[hwnd]) {
                s->hoverMap[hwnd] = true;
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else if (msg == WM_MOUSELEAVE) {
            s->hoverMap[hwnd] = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (msg == WM_DESTROY) {
            s->hoverMap.erase(hwnd);
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK DarkCheckProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    State* s = g_st;
    if (!s) return DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_MOUSEMOVE) {
        if (!s->hoverMap[hwnd]) {
            s->hoverMap[hwnd] = true;
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        s->hoverMap[hwnd] = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_ERASEBKGND) {
        return 1;
    } else if (msg == WM_ENABLE || msg == BM_SETCHECK || msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
        InvalidateRect(hwnd, nullptr, FALSE);
        return r;
    } else if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, s->brPanel);

        bool checked = (SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool hovered = s->hoverMap[hwnd];
        bool focused = (GetFocus() == hwnd);

        int boxSz = 16;
        int by = (rc.bottom - boxSz) / 2;
        RECT brc{ 0, by, boxSz, by + boxSz };
        if (checked) {
            FillRoundRect(hdc, brc, 5, hovered ? CLR_ACCENT_HI : CLR_ACCENT, hovered ? CLR_ACCENT_HI : CLR_ACCENT, 1);
            DrawCheckmark(hdc, brc.left, brc.top, RGB(255, 255, 255));
        } else {
            COLORREF bdr = focused ? CLR_ACCENT : (hovered ? CLR_BORDER_HI : RGB(71, 80, 99));
            FillRoundRect(hdc, brc, 5, hovered ? CLR_BG_HOVER : CLR_BG_INPUT, bdr, 1);
        }

        wchar_t text[256]{};
        GetWindowTextW(hwnd, text, 256);
        RECT trc{ boxSz + 9, 0, rc.right, rc.bottom };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, IsWindowEnabled(hwnd) ? CLR_TEXT : CLR_MUTED);
        SelectObject(hdc, s->fMain);
        DrawTextW(hdc, text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        EndPaint(hwnd, &ps);
        return 0;
    } else if (msg == WM_DESTROY) {
        s->hoverMap.erase(hwnd);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK FocusEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
        State* s = g_st;
        HWND par = GetParent(hwnd);
        if (s && par) {
            // Invalidate ONLY the exact rounded border rect around this control (zero flicker!)
            bool found = false;
            for (int t = 0; t < 4 && !found; ++t) {
                if (s->tabPanels[t] == par) {
                    for (const auto& fr : s->panelFrames[t]) {
                        if (fr.target == hwnd) {
                            RECT inv = fr.rc;
                            InflateRect(&inv, 2, 2);
                            InvalidateRect(par, &inv, FALSE);
                            found = true;
                            break;
                        }
                    }
                }
            }
            if (!found) {
                // Child edit inside editable ComboBox -> only repaint the combo itself
                InvalidateRect(par, nullptr, FALSE);
            }
        }
        return r;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK DarkComboProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR isDropListPtr) {
    State* s = g_st;
    bool isDropList = (isDropListPtr != 0);
    if (!s) return DefSubclassProc(hwnd, msg, wp, lp);

    if (msg == WM_MOUSEMOVE) {
        if (!s->hoverMap[hwnd]) {
            s->hoverMap[hwnd] = true;
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        s->hoverMap[hwnd] = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_ERASEBKGND) {
        return 1;
    } else if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
        InvalidateRect(hwnd, nullptr, FALSE);
        return r;
    } else if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);

        // Paint outer panel corners so rounded rect blends cleanly
        FillRect(hdc, &rc, s->brPanel);

        bool focused = (GetFocus() == hwnd);
        if (!focused && !isDropList) {
            COMBOBOXINFO cbi{ sizeof(cbi) };
            if (GetComboBoxInfo(hwnd, &cbi) && cbi.hwndItem == GetFocus()) focused = true;
        }
        bool hovered = s->hoverMap[hwnd];
        bool dropped = (SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0);
        COLORREF bdr = (focused || dropped) ? CLR_ACCENT : (hovered ? CLR_BORDER_HI : CLR_BORDER);

        FillRoundRect(hdc, rc, 7, CLR_BG_INPUT, bdr, 1);

        // Divider + chevron on right side
        int btnW = 28;
        int arrowX = rc.right - (btnW / 2);
        int arrowY = (rc.top + rc.bottom) / 2;
        if (hovered || dropped) {
            RECT arc{ rc.right - btnW, rc.top + 1, rc.right - 1, rc.bottom - 1 };
            HRGN rgn = CreateRoundRectRgn(rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1, 6, 6);
            SelectClipRgn(hdc, rgn);
            HBRUSH hbr = CreateSolidBrush(dropped ? CLR_BG_PRESS : CLR_BG_HOVER);
            FillRect(hdc, &arc, hbr);
            DeleteObject(hbr);
            SelectClipRgn(hdc, nullptr);
            DeleteObject(rgn);
        }
        DrawChevron(hdc, arrowX, arrowY, (focused || dropped) ? CLR_TEXT : CLR_MUTED);

        if (isDropList) {
            wchar_t text[512]{};
            int sel = (int)SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
            if (sel >= 0) SendMessageW(hwnd, CB_GETLBTEXT, sel, (LPARAM)text);
            RECT trc{ 10, 0, rc.right - btnW - 2, rc.bottom };
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, CLR_TEXT);
            SelectObject(hdc, s->fMain);
            DrawTextW(hdc, text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        EndPaint(hwnd, &ps);
        return 0;
    } else if (msg == WM_DESTROY) {
        s->hoverMap.erase(hwnd);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK DarkHeaderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    State* s = g_st;
    if (!s) return DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH hbr = CreateSolidBrush(CLR_HEADER_BG);
        FillRect(hdc, &rc, hbr);
        DeleteObject(hbr);

        int count = Header_GetItemCount(hwnd);
        SelectObject(hdc, s->fBold);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, CLR_MUTED);
        HPEN pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
        HGDIOBJ op = SelectObject(hdc, pen);

        for (int i = 0; i < count; ++i) {
            RECT irc{};
            Header_GetItemRect(hwnd, i, &irc);
            wchar_t buf[128]{};
            HDITEMW hdi{}; hdi.mask = HDI_TEXT; hdi.pszText = buf; hdi.cchTextMax = 128;
            Header_GetItem(hwnd, i, &hdi);
            RECT trc{ irc.left + 8, irc.top, irc.right - 6, irc.bottom };
            DrawTextW(hdc, buf, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            if (i < count - 1) {
                MoveToEx(hdc, irc.right - 1, irc.top + 4, nullptr);
                LineTo(hdc, irc.right - 1, irc.bottom - 4);
            }
        }
        MoveToEx(hdc, 0, rc.bottom - 1, nullptr);
        LineTo(hdc, rc.right, rc.bottom - 1);
        SelectObject(hdc, op);
        DeleteObject(pen);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static void DrawDarkButton(State* s, const DRAWITEMSTRUCT* dis, HFONT font, bool primary, bool activeTab, bool isTab, bool isDanger) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    bool hovered = s->hoverMap[dis->hwndItem];

    // Paint outer background behind rounded corners
    HBRUSH outerBr = CreateSolidBrush(isTab ? CLR_BG_MAIN : (GetParent(dis->hwndItem) == s->hwnd ? CLR_BG_MAIN : CLR_BG_PANEL));
    FillRect(hdc, &rc, outerBr);
    DeleteObject(outerBr);

    if (isTab) {
        if (activeTab) {
            RECT trc{ rc.left, rc.top, rc.right, rc.bottom + 2 };
            FillRoundRect(hdc, trc, 8, CLR_BG_PANEL, CLR_BORDER, 1);
            // Cover bottom border line so active tab flows cleanly into panel
            HBRUSH pbr = CreateSolidBrush(CLR_BG_PANEL);
            RECT bot{ rc.left + 1, rc.bottom - 3, rc.right - 1, rc.bottom };
            FillRect(hdc, &bot, pbr);
            DeleteObject(pbr);
            // Crisp accent top bar
            RECT bar{ rc.left + 14, rc.top + 1, rc.right - 14, rc.top + 3 };
            FillRoundRect(hdc, bar, 2, CLR_ACCENT, CLR_ACCENT, 0);
        } else if (hovered) {
            RECT trc{ rc.left + 2, rc.top + 2, rc.right - 2, rc.bottom - 2 };
            FillRoundRect(hdc, trc, 6, RGB(26, 29, 39), RGB(26, 29, 39), 0);
        }
    } else if (primary) {
        COLORREF fill = pressed ? CLR_ACCENT_DN : (hovered ? CLR_ACCENT_HI : CLR_ACCENT);
        FillRoundRect(hdc, rc, 7, fill, fill, 0);
    } else {
        COLORREF fill = pressed ? CLR_BG_PRESS : (hovered ? CLR_BG_HOVER : CLR_BG_INPUT);
        COLORREF bdr  = hovered ? CLR_BORDER_HI : CLR_BORDER;
        FillRoundRect(hdc, rc, 7, fill, bdr, 1);
    }

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    COLORREF tc = disabled ? CLR_BORDER : (primary ? RGB(255, 255, 255) : (isTab ? (activeTab ? CLR_TEXT : (hovered ? CLR_TEXT : CLR_MUTED)) : (isDanger && hovered ? CLR_DANGER_TXT : CLR_TEXT)));
    SetTextColor(hdc, tc);
    SelectObject(hdc, font);
    DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

// ------------------------------------------------------------
// ListView / Control Builders
// ------------------------------------------------------------
static void ListViewAddRow2(HWND lv, const std::wstring& c0, const std::wstring& c1) {
    int idx = ListView_GetItemCount(lv);
    LVITEMW it{}; it.mask = LVIF_TEXT; it.iItem = idx; it.pszText = const_cast<LPWSTR>(c0.c_str());
    ListView_InsertItem(lv, &it);
    ListView_SetItemText(lv, idx, 1, const_cast<LPWSTR>(c1.c_str()));
}

static void ListViewAddRow3(HWND lv, const std::wstring& c0, const std::wstring& c1, const std::wstring& c2) {
    int idx = ListView_GetItemCount(lv);
    LVITEMW it{}; it.mask = LVIF_TEXT; it.iItem = idx; it.pszText = const_cast<LPWSTR>(c0.c_str());
    ListView_InsertItem(lv, &it);
    ListView_SetItemText(lv, idx, 1, const_cast<LPWSTR>(c1.c_str()));
    ListView_SetItemText(lv, idx, 2, const_cast<LPWSTR>(c2.c_str()));
}

static std::wstring LvGetText(HWND lv, int row, int col) {
    wchar_t buf[1024]{};
    ListView_GetItemText(lv, row, col, buf, 1024);
    return std::wstring(buf);
}

static void SelectTab(State* s, int tab) {
    s->activeTab = tab;
    for (int i = 0; i < 4; ++i) ShowWindow(s->tabPanels[i], i == tab ? SW_SHOW : SW_HIDE);
    InvalidateRect(s->tab1Btn, nullptr, FALSE);
    InvalidateRect(s->tab2Btn, nullptr, FALSE);
    InvalidateRect(s->tab3Btn, nullptr, FALSE);
    InvalidateRect(s->tab4Btn, nullptr, FALSE);
}

static bool IsNetworkTrusted(State* s, const std::wstring& name) {
    std::wstring low = ToLow(name);
    for (const auto& t : s->trustedList) {
        std::wstring tl = ToLow(t);
        if (!tl.empty() && tl == low) return true;
    }
    return false;
}

static void SetNetworkTrusted(State* s, const std::wstring& name, bool trust) {
    if (name.empty()) return;
    std::wstring low = ToLow(name);
    if (trust) {
        if (!IsNetworkTrusted(s, name)) s->trustedList.push_back(name);
    } else {
        for (auto it = s->trustedList.begin(); it != s->trustedList.end();) {
            std::wstring tl = ToLow(*it);
            if (tl == low) it = s->trustedList.erase(it);
            else ++it;
        }
    }
}

static void PopulateNetworksList(State* s, bool rescan) {
    if (!s || !s->lvNets) return;
    if (rescan && s->onListNetworks) s->netItems = s->onListNetworks();
    // Ensure manually added trusted entries always appear even if not currently in range
    for (const auto& tn : s->trustedList) {
        bool exists = false;
        for (const auto& it : s->netItems) {
            if (ToLow(it.name) == ToLow(tn)) { exists = true; break; }
        }
        if (!exists) s->netItems.push_back({ tn, L"Saved", L"Allowlist", true });
    }
    ListView_DeleteAllItems(s->lvNets);
    for (auto& it : s->netItems) {
        it.trusted = IsNetworkTrusted(s, it.name);
        std::wstring trustStr = it.trusted ? L"Trusted (allowlist)"
            : (it.category == L"Private" || it.category == L"Domain") ? it.category
            : (it.category == L"Public" ? L"Public (untrusted)" : L"Not trusted");
        ListViewAddRow3(s->lvNets, it.name, it.status, trustStr);
    }
}

static std::wstring GetRuleFitText(HWND cb) {
    int sel = (int)SendMessageW(cb, CB_GETCURSEL, 0, 0);
    if (sel <= 0) return L"Default";
    static const wchar_t* opts[] = { L"Default", L"Fill", L"Fit", L"Stretch", L"Center" };
    return (sel >= 0 && sel < 5) ? opts[sel] : L"Default";
}

static void UpsertRule(State* s) {
    std::wstring sid = StripMonitorLabel(GetText(s->cbRuleId));
    std::wstring wp = GetText(s->edRuleWp);
    std::wstring fit = GetRuleFitText(s->cbRuleFit);
    if (sid.empty() || wp.empty()) return;
    int cnt = ListView_GetItemCount(s->lvRules);
    for (int i = 0; i < cnt; ++i) {
        if (ToLow(LvGetText(s->lvRules, i, 0)) == ToLow(sid)) {
            ListView_SetItemText(s->lvRules, i, 1, const_cast<LPWSTR>(fit.c_str()));
            ListView_SetItemText(s->lvRules, i, 2, const_cast<LPWSTR>(wp.c_str()));
            SetWindowTextW(s->cbRuleId, L""); SetWindowTextW(s->edRuleWp, L"");
            SendMessageW(s->cbRuleFit, CB_SETCURSEL, 0, 0);
            return;
        }
    }
    ListViewAddRow3(s->lvRules, sid, fit, wp);
    if (std::find(s->rawRuleIds.begin(), s->rawRuleIds.end(), sid) == s->rawRuleIds.end()) {
        s->rawRuleIds.push_back(sid);
        SendMessageW(s->cbRuleId, CB_ADDSTRING, 0, (LPARAM)sid.c_str());
    }
    SetWindowTextW(s->cbRuleId, L""); SetWindowTextW(s->edRuleWp, L"");
    SendMessageW(s->cbRuleFit, CB_SETCURSEL, 0, 0);
}

static void DeleteSelectedRows(HWND lv) {
    int idx = -1;
    while ((idx = ListView_GetNextItem(lv, -1, LVNI_SELECTED)) != -1) {
        ListView_DeleteItem(lv, idx);
    }
}

static HWND MkLabel(HWND parent, HINSTANCE hi, const wchar_t* text, int x, int y, int w, int h, HFONT font, int id = 0) {
    HWND hw = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    return hw;
}

static HWND MkEdit(State* s, int tabIdx, HWND parent, HINSTANCE hi, int id, const std::wstring& text, int x, int y, int w, int h, HFONT font, bool numOnly = false) {
    // Borderless EDIT inside a crisp custom-painted rounded frame!
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (numOnly ? ES_NUMBER | ES_CENTER : 0);
    int padX = numOnly ? 4 : 9;
    int innerH = h - 10;
    HWND hw = CreateWindowExW(0, L"EDIT", text.c_str(), style, x + padX, y + 5, w - padX * 2, innerH, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    SetWindowSubclass(hw, FocusEditProc, 1, 0);
    if (tabIdx >= 0 && tabIdx < 4) {
        s->panelFrames[tabIdx].push_back({ { x, y, x + w, y + h }, hw, false });
    }
    return hw;
}

static HWND MkCombo(State*, HWND parent, HINSTANCE hi, int id, bool dropList, int x, int y, int w, int h, int dropH, HFONT font) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | (dropList ? CBS_DROPDOWNLIST : (CBS_DROPDOWN | CBS_AUTOHSCROLL));
    HWND cb = CreateWindowExW(0, L"COMBOBOX", L"", style, x, y, w, dropH, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(cb, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(cb, CB_SETITEMHEIGHT, (WPARAM)-1, h - 6);
    SendMessageW(cb, CB_SETITEMHEIGHT, 0, 24);
    SetWindowTheme(cb, L"DarkMode_CFD", nullptr);
    SetWindowSubclass(cb, DarkComboProc, 1, dropList ? 1 : 0);
    if (!dropList) {
        COMBOBOXINFO cbi{ sizeof(cbi) };
        if (GetComboBoxInfo(cb, &cbi) && cbi.hwndItem) {
            SetWindowSubclass(cbi.hwndItem, FocusEditProc, 2, 0);
            // Make sure editable combo text area does not overlap our rounded right arrow
            MoveWindow(cbi.hwndItem, 9, 6, w - 38, h - 12, TRUE);
        }
    }
    return cb;
}

static HWND MkBtn(HWND parent, HINSTANCE hi, int id, const wchar_t* text, int x, int y, int w, int h, HFONT font) {
    HWND hw = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    SetWindowSubclass(hw, HoverBtnProc, 1, 0);
    return hw;
}

static HWND MkCheck(HWND parent, HINSTANCE hi, int id, const wchar_t* text, bool checked, int x, int y, int w, int h, HFONT font) {
    HWND hw = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(hw, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowSubclass(hw, DarkCheckProc, 1, 0);
    return hw;
}

static HWND MkListView(State* s, int tabIdx, HWND parent, HINSTANCE hi, int id, int x, int y, int w, int h, HFONT font) {
    HWND lv = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
        x + 1, y + 1, w - 2, h - 2, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SetWindowTheme(lv, L"DarkMode_Explorer", nullptr);
    ListView_SetBkColor(lv, CLR_BG_INPUT);
    ListView_SetTextBkColor(lv, CLR_BG_INPUT);
    ListView_SetTextColor(lv, CLR_TEXT);
    SendMessageW(lv, WM_SETFONT, (WPARAM)font, TRUE);
    HWND hdr = ListView_GetHeader(lv);
    if (hdr) SetWindowSubclass(hdr, DarkHeaderProc, 1, 0);
    if (tabIdx >= 0 && tabIdx < 4) {
        s->panelFrames[tabIdx].push_back({ { x, y, x + w, y + h }, lv, true });
    }
    return lv;
}

static void AddLvCol(HWND lv, int col, const wchar_t* title, int width) {
    LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.cx = width; c.pszText = const_cast<LPWSTR>(title);
    ListView_InsertColumn(lv, col, &c);
}

// ------------------------------------------------------------
// Commands & Window Procedures
// ------------------------------------------------------------
static LRESULT HandleCommand(State* s, WPARAM wp, LPARAM) {
    WORD id = LOWORD(wp);
    WORD code = HIWORD(wp);

    if (id == ID_TAB1) { SelectTab(s, 0); return 0; }
    if (id == ID_TAB2) { SelectTab(s, 1); return 0; }
    if (id == ID_TAB3) { SelectTab(s, 2); return 0; }
    if (id == ID_TAB4) { SelectTab(s, 3); return 0; }

    if (id == ID_MAIN_EDIT && code == EN_CHANGE) {
        RefreshThumb(s, s->thumbMain, s->bmpMain, s->vidMain, GetText(s->edMain), 68, 38);
        if (!s->initializing && s->hwnd) { s->pendingSave = true; SetTimer(s->hwnd, TIMER_AUTOSAVE, 350, nullptr); }
        return 0;
    }
    if (id == ID_SEC_EDIT && code == EN_CHANGE) {
        RefreshThumb(s, s->thumbSec, s->bmpSec, s->vidSec, GetText(s->edSec), 68, 38);
        if (!s->initializing && s->hwnd) { s->pendingSave = true; SetTimer(s->hwnd, TIMER_AUTOSAVE, 350, nullptr); }
        return 0;
    }
    if ((id == ID_LOCK_EDIT || id == ID_DEBOUNCE) && code == EN_CHANGE) {
        if (!s->initializing && s->hwnd) { s->pendingSave = true; SetTimer(s->hwnd, TIMER_AUTOSAVE, 350, nullptr); }
        return 0;
    }
    if (id == ID_FB_COMBO && (code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) {
        std::wstring val;
        if (code == CBN_SELCHANGE) {
            int sel = (int)SendMessageW(s->cbFb, CB_GETCURSEL, 0, 0);
            if (sel >= 0) {
                int len = (int)SendMessageW(s->cbFb, CB_GETLBTEXTLEN, sel, 0);
                if (len > 0) { val.resize(len + 1); SendMessageW(s->cbFb, CB_GETLBTEXT, sel, (LPARAM)&val[0]); val.resize(len); }
            }
        } else val = GetText(s->cbFb);
        RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, val, 224, 126);
        if (!s->initializing && s->hwnd) {
            if (code == CBN_SELCHANGE) PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
            else { s->pendingSave = true; SetTimer(s->hwnd, TIMER_AUTOSAVE, 350, nullptr); }
        }
        return 0;
    }
    if ((id == ID_PREF_COMBO || id == ID_FIT_COMBO) && code == CBN_SELCHANGE) {
        if (!s->initializing && s->hwnd) PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        return 0;
    }
    if (id == ID_CHK_AUTOFB || id == ID_CHK_FORCEFB || id == ID_CHK_PAUSE || id == ID_CHK_PAUSEFS ||
        id == ID_CHK_BATT || id == ID_CHK_TRAY || id == ID_CHK_LOCKSYNC || id == ID_CHK_HOTKEYS) {
        if (!s->initializing && s->hwnd) PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        return 0;
    }

    if (id == ID_MAIN_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edMain));
        if (!p.empty()) {
            SetWindowTextW(s->edMain, MakeRelative(s->rootDir, p).c_str());
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_SEC_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edSec));
        if (!p.empty()) {
            SetWindowTextW(s->edSec, MakeRelative(s->rootDir, p).c_str());
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_RULE_BR) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edRuleWp));
        if (!p.empty()) SetWindowTextW(s->edRuleWp, MakeRelative(s->rootDir, p).c_str());
        return 0;
    }
    if (id == ID_PRE_BR) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edPreWp));
        if (!p.empty()) {
            SetWindowTextW(s->edPreWp, MakeRelative(s->rootDir, p).c_str());
            if (GetText(s->edPreLbl).empty()) {
                size_t sl = p.find_last_of(L"\\/");
                std::wstring nm = sl == std::wstring::npos ? p : p.substr(sl + 1);
                size_t dt = nm.find_last_of(L'.');
                SetWindowTextW(s->edPreLbl, (dt == std::wstring::npos ? nm : nm.substr(0, dt)).c_str());
            }
        }
        return 0;
    }
    if (id == ID_RES_BR) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edResWp));
        if (!p.empty()) SetWindowTextW(s->edResWp, MakeRelative(s->rootDir, p).c_str());
        return 0;
    }
    if (id == ID_FB_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->cbFb));
        if (!p.empty()) {
            if (SendMessageW(s->cbFb, CB_FINDSTRINGEXACT, -1, (LPARAM)p.c_str()) == CB_ERR)
                SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)p.c_str());
            SetWindowTextW(s->cbFb, p.c_str());
            RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, p, 224, 126);
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_LOCK_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edLockWp));
        if (!p.empty()) {
            SetWindowTextW(s->edLockWp, MakeRelative(s->rootDir, p).c_str());
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_NET_REFRESH) {
        PopulateNetworksList(s, true);
        return 0;
    }
    if (id == ID_NET_TRUST) {
        std::wstring nm = GetText(s->edNetName);
        if (nm.empty()) {
            int sel = ListView_GetNextItem(s->lvNets, -1, LVNI_SELECTED);
            if (sel >= 0) nm = LvGetText(s->lvNets, sel, 0);
        }
        if (!nm.empty()) {
            SetNetworkTrusted(s, nm, true);
            SetWindowTextW(s->edNetName, L"");
            PopulateNetworksList(s, false);
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_NET_UNTRUST) {
        std::wstring nm = GetText(s->edNetName);
        if (nm.empty()) {
            int sel = ListView_GetNextItem(s->lvNets, -1, LVNI_SELECTED);
            if (sel >= 0) nm = LvGetText(s->lvNets, sel, 0);
        }
        if (!nm.empty()) {
            SetNetworkTrusted(s, nm, false);
            SetWindowTextW(s->edNetName, L"");
            PopulateNetworksList(s, false);
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }

    if (id == ID_IDENTIFY) { if (s->onIdentify) s->onIdentify(); return 0; }
    if (id == ID_RULE_ID && code == CBN_SELCHANGE) {
        int sel = (int)SendMessageW(s->cbRuleId, CB_GETCURSEL, 0, 0);
        if (sel >= 0) {
            int len = (int)SendMessageW(s->cbRuleId, CB_GETLBTEXTLEN, sel, 0);
            std::wstring txt(len + 1, L'\0');
            SendMessageW(s->cbRuleId, CB_GETLBTEXT, sel, (LPARAM)&txt[0]);
            txt.resize(len);
            std::wstring sid = StripMonitorLabel(txt);
            int cnt = ListView_GetItemCount(s->lvRules);
            for (int i = 0; i < cnt; ++i) {
                if (ToLow(LvGetText(s->lvRules, i, 0)) == ToLow(sid)) {
                    std::wstring ftxt = ToLow(LvGetText(s->lvRules, i, 1));
                    int fi = (ftxt == L"fill") ? 1 : (ftxt == L"fit") ? 2 : (ftxt == L"stretch") ? 3 : (ftxt == L"center") ? 4 : 0;
                    SendMessageW(s->cbRuleFit, CB_SETCURSEL, fi, 0);
                    SetWindowTextW(s->edRuleWp, LvGetText(s->lvRules, i, 2).c_str());
                    break;
                }
            }
        }
        return 0;
    }
    if (id == ID_RULE_ADD) { UpsertRule(s); PostMessageW(s->hwnd, WM_APP + 20, 0, 0); return 0; }
    if (id == ID_RULE_DEL) { DeleteSelectedRows(s->lvRules); PostMessageW(s->hwnd, WM_APP + 20, 0, 0); return 0; }
    if (id == ID_PRE_ADD) {
        std::wstring lb = GetText(s->edPreLbl), wp2 = GetText(s->edPreWp);
        if (!lb.empty() && !wp2.empty()) {
            ListViewAddRow2(s->lvPre, lb, wp2);
            SetWindowTextW(s->edPreLbl, L"");
            SetWindowTextW(s->edPreWp, L"");
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_PRE_DEL) { DeleteSelectedRows(s->lvPre); PostMessageW(s->hwnd, WM_APP + 20, 0, 0); return 0; }
    if (id == ID_RES_ADD) {
        int rw = _wtoi(GetText(s->edResW).c_str()), rh = _wtoi(GetText(s->edResH).c_str());
        std::wstring wp2 = GetText(s->edResWp);
        if (rw > 0 && rh > 0 && !wp2.empty()) {
            ListViewAddRow3(s->lvRes, std::to_wstring(rw), std::to_wstring(rh), wp2);
            SetWindowTextW(s->edResWp, L"");
            PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        }
        return 0;
    }
    if (id == ID_RES_DEL) { DeleteSelectedRows(s->lvRes); PostMessageW(s->hwnd, WM_APP + 20, 0, 0); return 0; }

    if (id == ID_BTN_FOLDER) { ShellExecuteW(nullptr, L"open", s->rootDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; }
    if (id == ID_BTN_LOG) { if (IsFile(s->logPath)) ShellExecuteW(nullptr, L"open", s->logPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; }
    if (id == ID_BTN_EXPORT) {
        wchar_t file[MAX_PATH * 2] = L"wallshift-config-backup.json";
        OPENFILENAMEW ofn{ sizeof(ofn) };
        ofn.hwndOwner = s->hwnd;
        ofn.lpstrFilter = L"JSON Config (*.json)\0*.json\0All Files\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH * 2;
        ofn.lpstrDefExt = L"json";
        ofn.lpstrTitle = L"Export WallShift Configuration";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn) && IsFile(s->configPath)) {
            CopyFileW(s->configPath.c_str(), file, FALSE);
        }
        return 0;
    }
    if (id == ID_BTN_IMPORT) {
        wchar_t file[MAX_PATH * 2]{};
        OPENFILENAMEW ofn{ sizeof(ofn) };
        ofn.hwndOwner = s->hwnd;
        ofn.lpstrFilter = L"JSON Config (*.json)\0*.json\0All Files\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH * 2;
        ofn.lpstrTitle = L"Import WallShift Configuration";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            if (s->onImported) s->onImported(file);
            DestroyWindow(s->hwnd);
        }
        return 0;
    }
    if (id == ID_PROF_SAVE) {
        std::wstring pname = GetText(s->cbProfile);
        if (pname.empty()) return 0;
        SettingsProfile prof;
        prof.name = pname;
        prof.mainWallpaper = GetText(s->edMain);
        prof.secondaryWallpaper = GetText(s->edSec);
        int ps = (int)SendMessageW(s->cbPref, CB_GETCURSEL, 0, 0);
        if (ps > 0) {
            int pl = (int)SendMessageW(s->cbPref, CB_GETLBTEXTLEN, ps, 0);
            std::wstring pt(pl + 1, L'\0');
            SendMessageW(s->cbPref, CB_GETLBTEXT, ps, (LPARAM)&pt[0]); pt.resize(pl);
            prof.preferredPrimaryId = StripMonitorLabel(pt);
        }
        int fs = (int)SendMessageW(s->cbFit, CB_GETCURSEL, 0, 0);
        static const wchar_t* fitNames[] = { L"Fill", L"Fit", L"Stretch", L"Center", L"Span" };
        prof.fitMode = (fs >= 0 && fs < 5) ? fitNames[fs] : L"Fill";
        int rc = ListView_GetItemCount(s->lvRules);
        for (int i = 0; i < rc; ++i) {
            std::wstring f = LvGetText(s->lvRules, i, 1);
            if (ToLow(f) == L"default") f.clear();
            prof.tvRules.push_back({ LvGetText(s->lvRules, i, 0), LvGetText(s->lvRules, i, 2), f });
        }
        int rsc = ListView_GetItemCount(s->lvRes);
        for (int i = 0; i < rsc; ++i) prof.resRules.push_back({ _wtoi(LvGetText(s->lvRes, i, 0).c_str()), _wtoi(LvGetText(s->lvRes, i, 1).c_str()), LvGetText(s->lvRes, i, 2) });

        bool updated = false;
        for (auto& ex : s->data.profiles) {
            if (ToLow(ex.name) == ToLow(pname)) { ex = prof; updated = true; break; }
        }
        if (!updated) {
            s->data.profiles.push_back(prof);
            SendMessageW(s->cbProfile, CB_ADDSTRING, 0, (LPARAM)pname.c_str());
        }
        PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
        if (HWND st = GetDlgItem(s->hwnd, ID_LBL_STATUS)) {
            std::wstring msg = (updated ? L"Updated profile '" : L"Saved profile '") + pname + L"'";
            SetWindowTextW(st, msg.c_str());
            SetTimer(s->hwnd, TIMER_STATUS_RESET, 1600, nullptr);
        }
        return 0;
    }
    if (id == ID_PROF_DEL) {
        std::wstring pname = GetText(s->cbProfile);
        if (pname.empty()) return 0;
        for (auto it = s->data.profiles.begin(); it != s->data.profiles.end(); ++it) {
            if (ToLow(it->name) == ToLow(pname)) {
                s->data.profiles.erase(it);
                int idx = (int)SendMessageW(s->cbProfile, CB_FINDSTRINGEXACT, -1, (LPARAM)pname.c_str());
                if (idx != CB_ERR) SendMessageW(s->cbProfile, CB_DELETESTRING, idx, 0);
                SetWindowTextW(s->cbProfile, L"");
                PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
                break;
            }
        }
        return 0;
    }
    if (id == ID_BTN_CANCEL || id == ID_BTN_SAVE) {
        SendMessageW(s->hwnd, WM_CLOSE, 0, 0);
        return 0;
    }
    return 0;
}

static bool IsValidOrEmptyMediaPath(const std::wstring& rootDir, const std::wstring& val) {
    if (val.empty()) return true;
    return IsFile(ResolvePath(rootDir, val));
}

static void AutoSaveNow(State* s, bool fromTyping) {
    if (!s || s->initializing || !s->onSave) return;
    if (s->hwnd) KillTimer(s->hwnd, TIMER_AUTOSAVE);
    s->pendingSave = false;

    std::wstring mainP = GetText(s->edMain);
    std::wstring secP  = GetText(s->edSec);
    std::wstring fbP   = GetText(s->cbFb);
    std::wstring lockP = GetText(s->edLockWp);
    if (fromTyping) {
        // Avoid flickering desktop to fallback while the user is halfway through typing a path
        if (!IsValidOrEmptyMediaPath(s->rootDir, mainP) ||
            !IsValidOrEmptyMediaPath(s->rootDir, secP) ||
            !IsValidOrEmptyMediaPath(s->rootDir, fbP) ||
            !IsValidOrEmptyMediaPath(s->rootDir, lockP)) {
            return;
        }
    }

    SettingsData out;
    out.autoFallback = (SendMessageW(s->chkAutoFb, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.forceFallback = (SendMessageW(s->chkForceFb, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.pauseAutoSwitching = (SendMessageW(s->chkPause, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.pauseAnimatedOnFullscreen = (SendMessageW(s->chkPauseFs, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.pauseAnimatedOnBattery = (SendMessageW(s->chkBatt, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.enableHotkeys = (SendMessageW(s->chkHotkeys, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.syncLockScreen = (SendMessageW(s->chkLockSync, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.showTrayIcon = (SendMessageW(s->chkTray, BM_GETCHECK, 0, 0) == BST_CHECKED);
    out.debounceMs = (std::max)(0, (std::min)(5000, _wtoi(GetText(s->edDebounce).c_str())));
    out.trustedNetworks = s->trustedList;
    static const wchar_t* fitNames[] = { L"Fill", L"Fit", L"Stretch", L"Center", L"Span" };
    int fsel = (int)SendMessageW(s->cbFit, CB_GETCURSEL, 0, 0);
    out.fitMode = (fsel >= 0 && fsel < 5) ? fitNames[fsel] : L"Fill";
    out.mainWallpaper = mainP;
    out.secondaryWallpaper = secP;
    out.fallbackWallpaper = fbP;
    out.lockScreenWallpaper = lockP;
    out.profiles = s->data.profiles;
    int psel = (int)SendMessageW(s->cbPref, CB_GETCURSEL, 0, 0);
    if (psel > 0) {
        int plen = (int)SendMessageW(s->cbPref, CB_GETLBTEXTLEN, psel, 0);
        std::wstring ptxt(plen + 1, L'\0');
        SendMessageW(s->cbPref, CB_GETLBTEXT, psel, (LPARAM)&ptxt[0]);
        ptxt.resize(plen);
        out.preferredPrimaryId = StripMonitorLabel(ptxt);
    }
    int rc = ListView_GetItemCount(s->lvRules);
    for (int i = 0; i < rc; ++i) {
        std::wstring f = LvGetText(s->lvRules, i, 1);
        if (ToLow(f) == L"default") f.clear();
        out.tvRules.push_back({ LvGetText(s->lvRules, i, 0), LvGetText(s->lvRules, i, 2), f });
    }
    int pc = ListView_GetItemCount(s->lvPre);
    for (int i = 0; i < pc; ++i) out.presets.push_back({ LvGetText(s->lvPre, i, 0), LvGetText(s->lvPre, i, 1) });
    int rsc = ListView_GetItemCount(s->lvRes);
    for (int i = 0; i < rsc; ++i) out.resRules.push_back({ _wtoi(LvGetText(s->lvRes, i, 0).c_str()), _wtoi(LvGetText(s->lvRes, i, 1).c_str()), LvGetText(s->lvRes, i, 2) });

    s->onSave(out);
    if (HWND st = GetDlgItem(s->hwnd, ID_LBL_STATUS)) {
        std::wstring msg = L"Saved \u00B7 " + (s->baseStatus.empty() ? L"All changes applied" : s->baseStatus);
        SetWindowTextW(st, msg.c_str());
        SetTimer(s->hwnd, TIMER_STATUS_RESET, 1400, nullptr);
    }
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    State* s = g_st;
    if (msg == WM_ERASEBKGND) return 1; // Double-buffered WM_PAINT eliminates flicker completely!
    if (msg == WM_CTLCOLORSTATIC && s) {
        HDC hdc = (HDC)wp;
        HWND ctrl = (HWND)lp;
        SetBkColor(hdc, CLR_BG_PANEL);
        SetTextColor(hdc, (GetDlgCtrlID(ctrl) == ID_LBL_MUTED) ? CLR_MUTED : CLR_TEXT);
        return (LRESULT)s->brPanel;
    }
    if (msg == WM_CTLCOLOREDIT && s) {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, CLR_BG_INPUT);
        SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)s->brInput;
    }
    if (msg == WM_CTLCOLORLISTBOX && s) {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, CLR_BG_INPUT);
        SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)s->brInput;
    }
    if (msg == WM_NOTIFY && s) {
        auto* nmh = reinterpret_cast<NMHDR*>(lp);
        if (nmh->idFrom == ID_NET_LV && nmh->code == NM_DBLCLK) {
            int sel = ListView_GetNextItem(s->lvNets, -1, LVNI_SELECTED);
            if (sel >= 0) {
                std::wstring netName = LvGetText(s->lvNets, sel, 0);
                if (!netName.empty()) {
                    SetNetworkTrusted(s, netName, !IsNetworkTrusted(s, netName));
                    PopulateNetworksList(s, false);
                    PostMessageW(s->hwnd, WM_APP + 20, 0, 0);
                }
            }
            return 0;
        }
    }
    if (msg == WM_DRAWITEM && s) {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis->CtlID == ID_MAIN_THUMB) { PaintThumb(dis->hDC, dis->rcItem, s->bmpMain, s->vidMain, s->fSub); return TRUE; }
        if (dis->CtlID == ID_SEC_THUMB)  { PaintThumb(dis->hDC, dis->rcItem, s->bmpSec, s->vidSec, s->fSub); return TRUE; }
        if (dis->CtlID == ID_FB_THUMB)   { PaintThumb(dis->hDC, dis->rcItem, s->bmpFb, s->vidFb, s->fSub); return TRUE; }
        bool isDanger = (dis->CtlID == ID_PROF_DEL || dis->CtlID == ID_RULE_DEL || dis->CtlID == ID_PRE_DEL || dis->CtlID == ID_RES_DEL || dis->CtlID == ID_NET_UNTRUST);
        DrawDarkButton(s, dis, s->fMain, false, false, false, isDanger);
        return TRUE;
    }
    if (msg == WM_COMMAND && s) return HandleCommand(s, wp, lp);
    if (msg == WM_PAINT && s) {
        PAINTSTRUCT ps{};
        HDC screen = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
        HDC mem = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, cw, ch);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);

        FillRect(mem, &rc, s->brMain);
        FillRoundRect(mem, rc, 10, CLR_BG_PANEL, CLR_BORDER, 1);

        int idx = -1;
        for (int i = 0; i < 4; ++i) {
            if (s->tabPanels[i] == hwnd) { idx = i; break; }
        }
        if (idx >= 0) {
            HWND focus = GetFocus();
            for (const auto& fr : s->panelFrames[idx]) {
                bool isFoc = (!fr.isListView && fr.target && fr.target == focus);
                FillRoundRect(mem, fr.rc, fr.isListView ? 6 : 7, CLR_BG_INPUT, isFoc ? CLR_ACCENT : CLR_BORDER, 1);
            }
            if (!s->panelDividers[idx].empty()) {
                HPEN pen = CreatePen(PS_SOLID, 1, CLR_DIVIDER);
                HGDIOBJ op = SelectObject(mem, pen);
                for (int dy : s->panelDividers[idx]) {
                    MoveToEx(mem, 20, dy, nullptr);
                    LineTo(mem, rc.right - 20, dy);
                }
                SelectObject(mem, op);
                DeleteObject(pen);
            }
        }
        BitBlt(screen, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    State* s = g_st;
    switch (msg) {
    case WM_ERASEBKGND:
        if (s) {
            RECT rc{}; GetClientRect(hwnd, &rc);
            FillRect((HDC)wp, &rc, s->brMain);
            return 1;
        }
        break;
    case WM_CTLCOLORSTATIC:
        if (s) {
            HDC hdc = (HDC)wp;
            HWND ctrl = (HWND)lp;
            int cid = GetDlgCtrlID(ctrl);
            SetBkColor(hdc, CLR_BG_MAIN);
            if (cid == ID_LBL_STATUS) {
                SetTextColor(hdc, s->data.statusFallback ? RGB(251, 191, 36) : RGB(52, 211, 153));
            } else {
                SetTextColor(hdc, (cid == ID_LBL_MUTED) ? CLR_MUTED : CLR_TEXT);
            }
            return (LRESULT)s->brMain;
        }
        break;
    case WM_DRAWITEM:
        if (s) {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            bool primary = (dis->CtlID == ID_BTN_SAVE);
            bool isTab = (dis->CtlID == ID_TAB1 || dis->CtlID == ID_TAB2 || dis->CtlID == ID_TAB3 || dis->CtlID == ID_TAB4);
            bool activeTab = (dis->CtlID == ID_TAB1 && s->activeTab == 0) ||
                (dis->CtlID == ID_TAB2 && s->activeTab == 1) ||
                (dis->CtlID == ID_TAB3 && s->activeTab == 2) ||
                (dis->CtlID == ID_TAB4 && s->activeTab == 3);
            HFONT f = (primary || activeTab) ? s->fBold : s->fMain;
            DrawDarkButton(s, dis, f, primary, activeTab, isTab, false);
            return TRUE;
        }
        break;
    case WM_DROPFILES:
        if (s) {
            HDROP hDrop = (HDROP)wp;
            wchar_t path[MAX_PATH * 2]{};
            if (DragQueryFileW(hDrop, 0, path, MAX_PATH * 2) > 0 && IsFile(path)) {
                POINT pt{};
                DragQueryPoint(hDrop, &pt);
                if (s->activeTab == 0) {
                    if (pt.y < 192) {
                        SetWindowTextW(s->edMain, MakeRelative(s->rootDir, path).c_str());
                        AutoSaveNow(s, false);
                    } else if (pt.y < 262) {
                        SetWindowTextW(s->edSec, MakeRelative(s->rootDir, path).c_str());
                        AutoSaveNow(s, false);
                    } else {
                        SetWindowTextW(s->edRuleWp, MakeRelative(s->rootDir, path).c_str());
                    }
                } else if (s->activeTab == 2) {
                    if (pt.y >= 340 && pt.y <= 430) {
                        SetWindowTextW(s->edLockWp, MakeRelative(s->rootDir, path).c_str());
                        AutoSaveNow(s, false);
                    } else {
                        std::wstring fp = path;
                        if (SendMessageW(s->cbFb, CB_FINDSTRINGEXACT, -1, (LPARAM)fp.c_str()) == CB_ERR)
                            SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)fp.c_str());
                        SetWindowTextW(s->cbFb, fp.c_str());
                        RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, fp, 224, 126);
                        AutoSaveNow(s, false);
                    }
                }
            }
            DragFinish(hDrop);
            return 0;
        }
        break;
    case WM_APP + 20:
        if (s) AutoSaveNow(s, false);
        return 0;
    case WM_TIMER:
        if (s) {
            if (wp == TIMER_AUTOSAVE) {
                AutoSaveNow(s, true);
            } else if (wp == TIMER_STATUS_RESET) {
                KillTimer(hwnd, TIMER_STATUS_RESET);
                if (HWND st = GetDlgItem(hwnd, ID_LBL_STATUS)) {
                    SetWindowTextW(st, s->baseStatus.c_str());
                }
            }
        }
        return 0;
    case WM_COMMAND:
        if (s) return HandleCommand(s, wp, lp);
        break;
    case WM_CLOSE:
        if (s && s->pendingSave) AutoSaveNow(s, true);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (s) {
            KillTimer(hwnd, TIMER_AUTOSAVE);
            KillTimer(hwnd, TIMER_STATUS_RESET);
            if (s->bmpMain) DeleteObject(s->bmpMain);
            if (s->bmpSec) DeleteObject(s->bmpSec);
            if (s->bmpFb) DeleteObject(s->bmpFb);
            if (s->fMain) DeleteObject(s->fMain);
            if (s->fBold) DeleteObject(s->fBold);
            if (s->fTitle) DeleteObject(s->fTitle);
            if (s->fSub) DeleteObject(s->fSub);
            if (s->brMain) DeleteObject(s->brMain);
            if (s->brPanel) DeleteObject(s->brPanel);
            if (s->brInput) DeleteObject(s->brInput);
            if (s->brPrev) DeleteObject(s->brPrev);
            delete s;
            g_st = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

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
) {
    if (g_st && g_st->hwnd && IsWindow(g_st->hwnd)) {
        ShowWindow(g_st->hwnd, SW_RESTORE);
        SetForegroundWindow(g_st->hwnd);
        return;
    }

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    static bool classesReg = false;
    if (!classesReg) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.hInstance = hInst; wc.lpfnWndProc = SettingsWndProc; wc.lpszClassName = SETTINGS_CLASS;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(CLR_BG_MAIN);
        RegisterClassExW(&wc);

        WNDCLASSEXW pc{ sizeof(pc) };
        pc.hInstance = hInst; pc.lpfnWndProc = PanelProc; pc.lpszClassName = PANEL_CLASS;
        pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        pc.hbrBackground = nullptr; // Double-buffered WM_PAINT
        RegisterClassExW(&pc);
        classesReg = true;
    }

    State* s = new State();
    g_st = s;
    s->hInst = hInst;
    s->rootDir = rootDir;
    s->configPath = configPath;
    s->logPath = logPath;
    s->iconPath = iconPath;
    s->monitors = monitors;
    s->data = initial;
    s->trustedList = initial.trustedNetworks;
    s->onIdentify = onIdentify;
    s->onSave = onSave;
    s->onImported = onImported;
    s->onListNetworks = onListNetworks;

    s->fMain  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fBold  = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->brMain  = CreateSolidBrush(CLR_BG_MAIN);
    s->brPanel = CreateSolidBrush(CLR_BG_PANEL);
    s->brInput = CreateSolidBrush(CLR_BG_INPUT);
    s->brPrev  = CreateSolidBrush(CLR_PREV_BG);

    const int winW = 700, winH = 656;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    s->hwnd = CreateWindowExW(0, SETTINGS_CLASS, L"WallShift Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        sx, sy, winW, winH, owner, nullptr, hInst, nullptr);
    if (!s->hwnd) { delete s; g_st = nullptr; return; }

    // Dark title bar (Win10/11) + rounded window corners (Win11)
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(s->hwnd, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(s->hwnd, 19, &dark, sizeof(dark));
    }
    DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(s->hwnd, 33, &cornerPref, sizeof(cornerPref));

    HICON hIco = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    if (!hIco && !iconPath.empty()) hIco = (HICON)LoadImageW(nullptr, iconPath.c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
    if (hIco) {
        SendMessageW(s->hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIco);
        SendMessageW(s->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIco);
    }

    // Header + Live status line (#6)
    MkLabel(s->hwnd, hInst, L"WallShift Settings", 24, 14, 240, 28, s->fTitle);
    s->baseStatus = initial.statusText.empty() ? L"Configure per-monitor wallpapers, presets, profiles, and fallback." : initial.statusText;
    MkLabel(s->hwnd, hInst, s->baseStatus.c_str(), 24, 44, 620, 20, s->fSub, ID_LBL_STATUS);

    // 4-Tab strip (no mnemonic underscores via DT_NOPREFIX!)
    s->tab1Btn = MkBtn(s->hwnd, hInst, ID_TAB1, L"Displays", 22, 74, 114, 36, s->fBold);
    s->tab2Btn = MkBtn(s->hwnd, hInst, ID_TAB2, L"Presets & Resolutions", 142, 74, 174, 36, s->fMain);
    s->tab3Btn = MkBtn(s->hwnd, hInst, ID_TAB3, L"Fallback & General", 322, 74, 156, 36, s->fMain);
    s->tab4Btn = MkBtn(s->hwnd, hInst, ID_TAB4, L"Network", 484, 74, 108, 36, s->fMain);

    for (int i = 0; i < 4; ++i) {
        s->tabPanels[i] = CreateWindowExW(0, PANEL_CLASS, L"", WS_CHILD | WS_CLIPCHILDREN | (i == 0 ? WS_VISIBLE : 0),
            22, 108, 640, 446, s->hwnd, nullptr, hInst, nullptr);
    }

    // ---------------- TAB 1: DISPLAYS ----------------
    // Panel inner grid: x = 20..616 (596px wide)
    HWND p1 = s->tabPanels[0];
    MkLabel(p1, hInst, L"Main monitor wallpaper", 20, 14, 240, 18, s->fBold);
    s->thumbMain = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 20, 36, 68, 38, p1, (HMENU)ID_MAIN_THUMB, hInst, nullptr);
    s->edMain = MkEdit(s, 0, p1, hInst, ID_MAIN_EDIT, initial.mainWallpaper, 98, 40, 418, 30, s->fMain);
    MkBtn(p1, hInst, ID_MAIN_BROWSE, L"Browse...", 524, 40, 92, 30, s->fMain);

    MkLabel(p1, hInst, L"Secondary monitor wallpaper", 20, 84, 260, 18, s->fBold);
    s->thumbSec = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 20, 106, 68, 38, p1, (HMENU)ID_SEC_THUMB, hInst, nullptr);
    s->edSec = MkEdit(s, 0, p1, hInst, ID_SEC_EDIT, initial.secondaryWallpaper, 98, 110, 418, 30, s->fMain);
    MkBtn(p1, hInst, ID_SEC_BROWSE, L"Browse...", 524, 110, 92, 30, s->fMain);

    s->panelDividers[0].push_back(156);

    MkLabel(p1, hInst, L"Preferred primary monitor", 20, 166, 240, 18, s->fBold);
    MkLabel(p1, hInst, L"Fit mode", 480, 166, 120, 18, s->fBold);
    s->cbPref = MkCombo(s, p1, hInst, ID_PREF_COMBO, true, 20, 188, 292, 30, 220, s->fMain);
    SendMessageW(s->cbPref, CB_ADDSTRING, 0, (LPARAM)L"(Auto)");
    int prefIdx = 0;
    for (size_t i = 0; i < monitors.size(); ++i) {
        SendMessageW(s->cbPref, CB_ADDSTRING, 0, (LPARAM)monitors[i].label.c_str());
        if (!initial.preferredPrimaryId.empty() && monitors[i].shortId == initial.preferredPrimaryId) prefIdx = (int)i + 1;
    }
    if (!initial.preferredPrimaryId.empty() && prefIdx == 0) {
        SendMessageW(s->cbPref, CB_ADDSTRING, 0, (LPARAM)initial.preferredPrimaryId.c_str());
        prefIdx = (int)monitors.size() + 1;
    }
    SendMessageW(s->cbPref, CB_SETCURSEL, prefIdx, 0);
    HWND idBtn = MkBtn(p1, hInst, ID_IDENTIFY, L"Identify Monitors", 322, 188, 148, 30, s->fMain);
    EnableWindow(idBtn, onIdentify != nullptr);

    s->cbFit = MkCombo(s, p1, hInst, ID_FIT_COMBO, true, 480, 188, 136, 30, 220, s->fMain);
    static const wchar_t* fitOpts[] = { L"Fill", L"Fit", L"Stretch", L"Center", L"Span" };
    int fitIdx = 0;
    for (int i = 0; i < 5; ++i) {
        SendMessageW(s->cbFit, CB_ADDSTRING, 0, (LPARAM)fitOpts[i]);
        if (ToLow(initial.fitMode) == ToLow(fitOpts[i])) fitIdx = i;
    }
    SendMessageW(s->cbFit, CB_SETCURSEL, fitIdx, 0);

    MkLabel(p1, hInst, L"Per-monitor rules (TV / specific ShortId, optional per-monitor fit override)", 20, 232, 540, 18, s->fBold);
    s->lvRules = MkListView(s, 0, p1, hInst, ID_RULES_LV, 20, 254, 600, 134, s->fMain);
    AddLvCol(s->lvRules, 0, L"Monitor ID", 170);
    AddLvCol(s->lvRules, 1, L"Fit", 72);
    AddLvCol(s->lvRules, 2, L"Wallpaper", 336);
    for (const auto& r : initial.tvRules) ListViewAddRow3(s->lvRules, r.shortId, r.fitMode.empty() ? L"Default" : r.fitMode, r.wallpaper);

    s->cbRuleId = MkCombo(s, p1, hInst, ID_RULE_ID, false, 20, 398, 148, 30, 220, s->fMain);
    for (const auto& m : monitors) {
        SendMessageW(s->cbRuleId, CB_ADDSTRING, 0, (LPARAM)m.label.c_str());
        s->rawRuleIds.push_back(m.shortId);
    }
    for (const auto& r : initial.tvRules) {
        if (std::find(s->rawRuleIds.begin(), s->rawRuleIds.end(), r.shortId) == s->rawRuleIds.end()) {
            SendMessageW(s->cbRuleId, CB_ADDSTRING, 0, (LPARAM)r.shortId.c_str());
            s->rawRuleIds.push_back(r.shortId);
        }
    }
    s->cbRuleFit = MkCombo(s, p1, hInst, ID_RULE_FIT, true, 174, 398, 86, 30, 200, s->fMain);
    static const wchar_t* ruleFitOpts[] = { L"Default", L"Fill", L"Fit", L"Stretch", L"Center" };
    for (int i = 0; i < 5; ++i) SendMessageW(s->cbRuleFit, CB_ADDSTRING, 0, (LPARAM)ruleFitOpts[i]);
    SendMessageW(s->cbRuleFit, CB_SETCURSEL, 0, 0);

    s->edRuleWp = MkEdit(s, 0, p1, hInst, ID_RULE_WP, L"", 266, 398, 144, 30, s->fMain);
    MkBtn(p1, hInst, ID_RULE_BR, L"...", 416, 398, 36, 30, s->fMain);
    MkBtn(p1, hInst, ID_RULE_ADD, L"Add", 460, 398, 74, 30, s->fMain);
    MkBtn(p1, hInst, ID_RULE_DEL, L"Remove", 542, 398, 78, 30, s->fMain);

    // ---------------- TAB 2: PRESETS & RESOLUTIONS ----------------
    HWND p2 = s->tabPanels[1];
    MkLabel(p2, hInst, L"Tray quick-switch presets (leave empty to auto-list Photos/)", 20, 14, 520, 18, s->fBold);
    s->lvPre = MkListView(s, 1, p2, hInst, ID_PRE_LV, 20, 36, 600, 134, s->fMain);
    AddLvCol(s->lvPre, 0, L"Label", 168);
    AddLvCol(s->lvPre, 1, L"Wallpaper", 412);
    for (const auto& pr : initial.presets) ListViewAddRow2(s->lvPre, pr.label, pr.wallpaper);
    s->edPreLbl = MkEdit(s, 1, p2, hInst, ID_PRE_LBL, L"", 20, 178, 146, 30, s->fMain);
    s->edPreWp = MkEdit(s, 1, p2, hInst, ID_PRE_WP, L"", 174, 178, 234, 30, s->fMain);
    MkBtn(p2, hInst, ID_PRE_BR, L"...", 416, 178, 36, 30, s->fMain);
    MkBtn(p2, hInst, ID_PRE_ADD, L"Add", 460, 178, 74, 30, s->fMain);
    MkBtn(p2, hInst, ID_PRE_DEL, L"Remove", 542, 178, 78, 30, s->fMain);

    s->panelDividers[1].push_back(224);

    MkLabel(p2, hInst, L"Resolution rules (e.g. portrait / landscape displays)", 20, 236, 480, 18, s->fBold);
    s->lvRes = MkListView(s, 1, p2, hInst, ID_RES_LV, 20, 258, 600, 130, s->fMain);
    AddLvCol(s->lvRes, 0, L"Width", 74);
    AddLvCol(s->lvRes, 1, L"Height", 74);
    AddLvCol(s->lvRes, 2, L"Wallpaper", 432);
    for (const auto& rr : initial.resRules) ListViewAddRow3(s->lvRes, std::to_wstring(rr.width), std::to_wstring(rr.height), rr.wallpaper);
    s->edResW = MkEdit(s, 1, p2, hInst, ID_RES_W, L"1920", 20, 398, 60, 30, s->fMain, true);
    MkLabel(p2, hInst, L"x", 84, 404, 14, 20, s->fSub);
    s->edResH = MkEdit(s, 1, p2, hInst, ID_RES_H, L"1080", 98, 398, 60, 30, s->fMain, true);
    s->edResWp = MkEdit(s, 1, p2, hInst, ID_RES_WP, L"", 166, 398, 242, 30, s->fMain);
    MkBtn(p2, hInst, ID_RES_BR, L"...", 416, 398, 36, 30, s->fMain);
    MkBtn(p2, hInst, ID_RES_ADD, L"Add", 460, 398, 74, 30, s->fMain);
    MkBtn(p2, hInst, ID_RES_DEL, L"Remove", 542, 398, 78, 30, s->fMain);

    // ---------------- TAB 3: FALLBACK & GENERAL ----------------
    HWND p3 = s->tabPanels[2];
    MkLabel(p3, hInst, L"Fallback wallpaper (used when untrusted Wi-Fi or Force fallback is active)", 20, 16, 560, 18, s->fBold);
    s->cbFb = MkCombo(s, p3, hInst, ID_FB_COMBO, false, 20, 38, 500, 30, 240, s->fMain);
    std::vector<std::wstring> winWps;
    CollectWindowsWallpapers(L"C:\\Windows\\Web\\Wallpaper", winWps);
    std::sort(winWps.begin(), winWps.end());
    for (const auto& wp : winWps) SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)wp.c_str());
    if (!initial.fallbackWallpaper.empty()) {
        if (SendMessageW(s->cbFb, CB_FINDSTRINGEXACT, -1, (LPARAM)initial.fallbackWallpaper.c_str()) == CB_ERR)
            SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)initial.fallbackWallpaper.c_str());
        SetWindowTextW(s->cbFb, initial.fallbackWallpaper.c_str());
    }
    MkBtn(p3, hInst, ID_FB_BROWSE, L"Browse...", 528, 38, 92, 30, s->fMain);

    s->thumbFb = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 20, 84, 224, 126, p3, (HMENU)ID_FB_THUMB, hInst, nullptr);
    s->chkForceFb = MkCheck(p3, hInst, ID_CHK_FORCEFB, L"Force fallback wallpaper right now", initial.forceFallback, 266, 80, 354, 24, s->fMain);
    s->chkPause   = MkCheck(p3, hInst, ID_CHK_PAUSE,   L"Pause auto-switching", initial.pauseAutoSwitching, 266, 107, 354, 24, s->fMain);
    s->chkPauseFs = MkCheck(p3, hInst, ID_CHK_PAUSEFS, L"Pause video wallpapers on fullscreen apps", initial.pauseAnimatedOnFullscreen, 266, 134, 354, 24, s->fMain);
    s->chkBatt    = MkCheck(p3, hInst, ID_CHK_BATT,    L"Pause video wallpapers on battery power", initial.pauseAnimatedOnBattery, 266, 161, 354, 24, s->fMain);
    s->chkTray    = MkCheck(p3, hInst, ID_CHK_TRAY,    L"Show system tray icon (restart to apply)", initial.showTrayIcon, 266, 188, 354, 24, s->fMain);

    s->panelDividers[2].push_back(228);

    // Custom Lock Screen image picker (separate from Fallback!)
    s->chkLockSync = MkCheck(p3, hInst, ID_CHK_LOCKSYNC, L"Sync custom image to Windows lock screen (leave blank to use Fallback)", initial.syncLockScreen, 20, 240, 560, 24, s->fBold);
    s->edLockWp = MkEdit(s, 2, p3, hInst, ID_LOCK_EDIT, initial.lockScreenWallpaper, 20, 268, 500, 30, s->fMain);
    MkBtn(p3, hInst, ID_LOCK_BROWSE, L"Browse...", 528, 268, 92, 30, s->fMain);

    s->panelDividers[2].push_back(312);

    // Hotkeys & Debounce row
    s->chkHotkeys = MkCheck(p3, hInst, ID_CHK_HOTKEYS, L"Global hotkeys (Ctrl+Alt+F fallback, H icons, I identify)", initial.enableHotkeys, 20, 326, 396, 26, s->fMain);
    MkLabel(p3, hInst, L"Debounce (ms):", 452, 330, 96, 20, s->fMain);
    s->edDebounce = MkEdit(s, 2, p3, hInst, ID_DEBOUNCE, std::to_wstring(initial.debounceMs), 554, 324, 66, 30, s->fMain, true);

    s->panelDividers[2].push_back(366);

    // Flush-right Profile row
    MkLabel(p3, hInst, L"Save current setup as profile", 20, 376, 240, 18, s->fBold);
    s->cbProfile = MkCombo(s, p3, hInst, ID_PROF_COMBO, false, 20, 398, 372, 30, 200, s->fMain);
    for (const auto& pr : initial.profiles) SendMessageW(s->cbProfile, CB_ADDSTRING, 0, (LPARAM)pr.name.c_str());
    MkBtn(p3, hInst, ID_PROF_SAVE, L"Save Profile", 402, 398, 106, 30, s->fMain);
    MkBtn(p3, hInst, ID_PROF_DEL, L"Delete Profile", 514, 398, 106, 30, s->fMain);

    // ---------------- TAB 4: NETWORK ----------------
    HWND p4 = s->tabPanels[3];
    s->chkAutoFb = MkCheck(p4, hInst, ID_CHK_AUTOFB, L"Automatically switch to fallback wallpaper on Public / untrusted Wi-Fi", initial.autoFallback, 20, 16, 600, 24, s->fBold);
    MkLabel(p4, hInst, L"Connected, nearby & saved networks (double-click any row to toggle Trusted)", 20, 52, 490, 18, s->fSub, ID_LBL_MUTED);
    MkBtn(p4, hInst, ID_NET_REFRESH, L"Refresh", 530, 46, 90, 28, s->fMain);

    s->lvNets = MkListView(s, 3, p4, hInst, ID_NET_LV, 20, 82, 600, 300, s->fMain);
    AddLvCol(s->lvNets, 0, L"Network / Wi-Fi", 296);
    AddLvCol(s->lvNets, 1, L"Status", 112);
    AddLvCol(s->lvNets, 2, L"Trust", 170);
    PopulateNetworksList(s, true);

    s->edNetName = MkEdit(s, 3, p4, hInst, ID_NET_EDIT, L"", 20, 398, 372, 30, s->fMain);
    MkBtn(p4, hInst, ID_NET_TRUST, L"Trust / Add", 402, 398, 106, 30, s->fMain);
    MkBtn(p4, hInst, ID_NET_UNTRUST, L"Untrust", 514, 398, 106, 30, s->fMain);

    // Bottom action bar (aligned with panel edges x=22..662)
    MkBtn(s->hwnd, hInst, ID_BTN_FOLDER, L"Folder", 22, 570, 72, 36, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_LOG, L"Log", 102, 570, 58, 36, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_EXPORT, L"Export...", 168, 570, 84, 36, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_IMPORT, L"Import...", 260, 570, 84, 36, s->fMain);
    MkLabel(s->hwnd, hInst, L"Changes save automatically", 362, 580, 184, 20, s->fSub, ID_LBL_MUTED);
    MkBtn(s->hwnd, hInst, ID_BTN_SAVE, L"Close", 554, 570, 108, 36, s->fBold);

    // Enable Drag-and-Drop onto Settings window
    DragAcceptFiles(s->hwnd, TRUE);

    // Load crisp cover-fit WIC thumbnails in ~5 ms total!
    RefreshThumb(s, s->thumbMain, s->bmpMain, s->vidMain, initial.mainWallpaper, 68, 38);
    RefreshThumb(s, s->thumbSec, s->bmpSec, s->vidSec, initial.secondaryWallpaper, 68, 38);
    RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, initial.fallbackWallpaper, 224, 126);

    s->initializing = false;
    ShowWindow(s->hwnd, SW_SHOW);
    UpdateWindow(s->hwnd);
    SetForegroundWindow(s->hwnd);
}

void UpdateNativeSettingsStatus(const std::wstring& statusText, bool isFallback) {
    if (!g_st || !g_st->hwnd || !IsWindow(g_st->hwnd)) return;
    g_st->baseStatus = statusText;
    g_st->data.statusFallback = isFallback;
    if (HWND st = GetDlgItem(g_st->hwnd, ID_LBL_STATUS)) {
        SetWindowTextW(st, statusText.c_str());
        InvalidateRect(st, nullptr, TRUE);
    }
}
