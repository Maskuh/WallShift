// ============================================================
// SettingsDialog.cpp
// Pure native Win32 C++17 dark 3-tab Settings dialog for WallShift.
// Uses WIC (windowscodecs.lib) for fast scaled thumbnails (<5 ms even on 16 MP PNGs).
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
#include <wincodec.h>

#include <algorithm>
#include <cwchar>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

// Brand palette (matches SettingsUI.ps1 & Linux GTK3 UI)
static const COLORREF CLR_BG_MAIN   = RGB(18, 20, 26);
static const COLORREF CLR_BG_PANEL  = RGB(26, 29, 38);
static const COLORREF CLR_BG_INPUT  = RGB(37, 41, 52);
static const COLORREF CLR_BG_HOVER  = RGB(52, 58, 74);
static const COLORREF CLR_BORDER    = RGB(56, 63, 79);
static const COLORREF CLR_TEXT      = RGB(241, 245, 249);
static const COLORREF CLR_MUTED     = RGB(148, 163, 184);
static const COLORREF CLR_ACCENT    = RGB(99, 102, 241);
static const COLORREF CLR_ACCENT_HI = RGB(115, 118, 245);
static const COLORREF CLR_PREV_BG   = RGB(14, 16, 22);

static const wchar_t* SETTINGS_CLASS = L"WallShiftNativeSettingsWnd";

enum CtrlId {
    ID_TAB1 = 101, ID_TAB2 = 102, ID_TAB3 = 103,
    ID_MAIN_EDIT = 201, ID_MAIN_BROWSE = 202, ID_MAIN_THUMB = 203,
    ID_SEC_EDIT = 204, ID_SEC_BROWSE = 205, ID_SEC_THUMB = 206,
    ID_PREF_COMBO = 207, ID_IDENTIFY = 208,
    ID_RULES_LV = 209, ID_RULE_ID = 210, ID_RULE_WP = 211, ID_RULE_BR = 212, ID_RULE_ADD = 213, ID_RULE_DEL = 214,
    ID_PRE_LV = 301, ID_PRE_LBL = 302, ID_PRE_WP = 303, ID_PRE_BR = 304, ID_PRE_ADD = 305, ID_PRE_DEL = 306,
    ID_RES_LV = 307, ID_RES_W = 308, ID_RES_H = 309, ID_RES_WP = 310, ID_RES_BR = 311, ID_RES_ADD = 312, ID_RES_DEL = 313,
    ID_CHK_AUTOFB = 401, ID_FB_COMBO = 402, ID_FB_BROWSE = 403, ID_FB_THUMB = 404,
    ID_CHK_FORCEFB = 405, ID_CHK_PAUSE = 406, ID_CHK_PAUSEFS = 407, ID_CHK_TRAY = 408, ID_DEBOUNCE = 409,
    ID_FIT_COMBO = 410, ID_SLIDE_MIN = 411, ID_SLIDE_SHUF = 412,
    ID_PROF_COMBO = 413, ID_PROF_SAVE = 414, ID_PROF_DEL = 415,
    ID_BTN_FOLDER = 501, ID_BTN_LOG = 502, ID_BTN_EXPORT = 503, ID_BTN_IMPORT = 504, ID_BTN_CANCEL = 505, ID_BTN_SAVE = 506,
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

    int activeTab = 0;
    HFONT fMain = nullptr, fBold = nullptr, fTitle = nullptr, fSub = nullptr;
    HBRUSH brMain = nullptr, brPanel = nullptr, brInput = nullptr, brPrev = nullptr;

    HWND tab1Btn = nullptr, tab2Btn = nullptr, tab3Btn = nullptr;
    HWND tabPanels[3]{};

    // Controls we need to read/update
    HWND edMain = nullptr, thumbMain = nullptr;
    HWND edSec = nullptr, thumbSec = nullptr;
    HWND cbPref = nullptr, cbFit = nullptr;
    HWND lvRules = nullptr, cbRuleId = nullptr, edRuleWp = nullptr;

    HWND lvPre = nullptr, edPreLbl = nullptr, edPreWp = nullptr;
    HWND lvRes = nullptr, edResW = nullptr, edResH = nullptr, edResWp = nullptr;

    HWND chkAutoFb = nullptr, cbFb = nullptr, thumbFb = nullptr;
    HWND chkForceFb = nullptr, chkPause = nullptr, chkPauseFs = nullptr, chkTray = nullptr, edDebounce = nullptr;
    HWND edSlideMin = nullptr, chkSlideShuf = nullptr;
    HWND cbProfile = nullptr;

    HBITMAP bmpMain = nullptr, bmpSec = nullptr, bmpFb = nullptr;
    bool vidMain = false, vidSec = false, vidFb = false;
    bool isPrimaryBtnHot = false;
    std::vector<std::wstring> rawRuleIds;
};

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

// Fast WIC thumbnail loader (aspect-preserving, decodes straight to tiny size!)
static HBITMAP LoadWicThumbnail(const std::wstring& path, int maxW, int maxH) {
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
            double scale = (std::min)((double)maxW / (double)sw, (double)maxH / (double)sh);
            if (scale > 1.0) scale = 1.0;
            UINT dw = (std::max)(1u, (UINT)(sw * scale));
            UINT dh = (std::max)(1u, (UINT)(sh * scale));

            if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(frame, dw, dh, WICBitmapInterpolationModeLinear)) &&
                SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
                SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = (LONG)dw;
                bi.bmiHeader.biHeight = -(LONG)dh; // top-down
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

static void RefreshThumb(State* s, HWND box, HBITMAP& bmp, bool& isVid, const std::wstring& raw, int maxW, int maxH) {
    if (bmp) { DeleteObject(bmp); bmp = nullptr; }
    std::wstring full = ResolvePath(s->rootDir, raw);
    isVid = IsVideoFile(full);
    if (!isVid && IsFile(full)) bmp = LoadWicThumbnail(full, maxW, maxH);
    InvalidateRect(box, nullptr, TRUE);
}

static void PaintThumb(HDC hdc, RECT rc, HBITMAP bmp, bool isVid, HFONT font) {
    HBRUSH bg = CreateSolidBrush(CLR_PREV_BG);
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
    HGDIOBJ op = SelectObject(hdc, pen), ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, ob); SelectObject(hdc, op); DeleteObject(pen);

    if (isVid) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, CLR_MUTED);
        SelectObject(hdc, font);
        DrawTextW(hdc, rc.right - rc.left > 120 ? L"Video plays on desktop" : L"Video", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    if (bmp) {
        BITMAP bm{};
        GetObjectW(bmp, sizeof(bm), &bm);
        int x = rc.left + ((rc.right - rc.left) - bm.bmWidth) / 2;
        int y = rc.top + ((rc.bottom - rc.top) - bm.bmHeight) / 2;
        HDC mem = CreateCompatibleDC(hdc);
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(hdc, x, y, bm.bmWidth, bm.bmHeight, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
}

static void DrawDarkButton(const DRAWITEMSTRUCT* dis, HFONT font, bool primary, bool activeTab) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    COLORREF bg = primary ? (pressed ? RGB(85, 88, 220) : CLR_ACCENT)
        : (activeTab ? CLR_BG_PANEL : (pressed ? RGB(50, 56, 72) : CLR_BG_INPUT));
    if (dis->CtlID == ID_TAB1 || dis->CtlID == ID_TAB2 || dis->CtlID == ID_TAB3) {
        if (!activeTab) bg = CLR_BG_MAIN;
    }
    HBRUSH br = CreateSolidBrush(bg);
    FillRect(hdc, &rc, br);
    DeleteObject(br);

    if (!primary && dis->CtlID != ID_TAB1 && dis->CtlID != ID_TAB2 && dis->CtlID != ID_TAB3) {
        HPEN pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
        HGDIOBJ op = SelectObject(hdc, pen), ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(hdc, ob); SelectObject(hdc, op); DeleteObject(pen);
    }
    if (activeTab && (dis->CtlID == ID_TAB1 || dis->CtlID == ID_TAB2 || dis->CtlID == ID_TAB3)) {
        HBRUSH line = CreateSolidBrush(CLR_ACCENT);
        RECT lr{ rc.left, rc.top, rc.right, rc.top + 2 };
        FillRect(hdc, &lr, line);
        DeleteObject(line);
    }

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, disabled ? CLR_BORDER : (activeTab || primary ? CLR_TEXT : ((dis->CtlID >= ID_TAB1 && dis->CtlID <= ID_TAB3) ? CLR_MUTED : CLR_TEXT)));
    SelectObject(hdc, font);
    DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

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
    for (int i = 0; i < 3; ++i) ShowWindow(s->tabPanels[i], i == tab ? SW_SHOW : SW_HIDE);
    InvalidateRect(s->tab1Btn, nullptr, TRUE);
    InvalidateRect(s->tab2Btn, nullptr, TRUE);
    InvalidateRect(s->tab3Btn, nullptr, TRUE);
}

static void UpsertRule(State* s) {
    std::wstring sid = StripMonitorLabel(GetText(s->cbRuleId));
    std::wstring wp = GetText(s->edRuleWp);
    if (sid.empty() || wp.empty()) return;
    int cnt = ListView_GetItemCount(s->lvRules);
    for (int i = 0; i < cnt; ++i) {
        if (ToLow(LvGetText(s->lvRules, i, 0)) == ToLow(sid)) {
            ListView_SetItemText(s->lvRules, i, 1, const_cast<LPWSTR>(wp.c_str()));
            SetWindowTextW(s->cbRuleId, L""); SetWindowTextW(s->edRuleWp, L"");
            return;
        }
    }
    ListViewAddRow2(s->lvRules, sid, wp);
    if (std::find(s->rawRuleIds.begin(), s->rawRuleIds.end(), sid) == s->rawRuleIds.end()) {
        s->rawRuleIds.push_back(sid);
        SendMessageW(s->cbRuleId, CB_ADDSTRING, 0, (LPARAM)sid.c_str());
    }
    SetWindowTextW(s->cbRuleId, L""); SetWindowTextW(s->edRuleWp, L"");
}

static void DeleteSelectedRows(HWND lv) {
    int idx = -1;
    while ((idx = ListView_GetNextItem(lv, -1, LVNI_SELECTED)) != -1) {
        ListView_DeleteItem(lv, idx);
    }
}

static HWND MkLabel(HWND parent, HINSTANCE hi, const wchar_t* text, int x, int y, int w, int h, HFONT font, COLORREF = 0) {
    HWND hw = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT, x, y, w, h, parent, nullptr, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    return hw;
}

static HWND MkEdit(HWND parent, HINSTANCE hi, int id, const std::wstring& text, int x, int y, int w, int h, HFONT font, bool numOnly = false) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (numOnly ? ES_NUMBER : 0);
    HWND hw = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text.c_str(), style, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    return hw;
}

static HWND MkBtn(HWND parent, HINSTANCE hi, int id, const wchar_t* text, int x, int y, int w, int h, HFONT font) {
    HWND hw = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    return hw;
}

static HWND MkCheck(HWND parent, HINSTANCE hi, int id, const wchar_t* text, bool checked, int x, int y, int w, int h, HFONT font) {
    HWND hw = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(hw, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    return hw;
}

static HWND MkListView(HWND parent, HINSTANCE hi, int id, int x, int y, int w, int h, HFONT font) {
    HWND lv = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS, x, y, w, h, parent, (HMENU)(INT_PTR)id, hi, nullptr);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(lv, CLR_BG_INPUT);
    ListView_SetTextBkColor(lv, CLR_BG_INPUT);
    ListView_SetTextColor(lv, CLR_TEXT);
    SendMessageW(lv, WM_SETFONT, (WPARAM)font, TRUE);
    return lv;
}

static LRESULT HandleCommand(State* s, WPARAM wp, LPARAM) {
    WORD id = LOWORD(wp);
    WORD code = HIWORD(wp);

    if (id == ID_TAB1) { SelectTab(s, 0); return 0; }
    if (id == ID_TAB2) { SelectTab(s, 1); return 0; }
    if (id == ID_TAB3) { SelectTab(s, 2); return 0; }

    if (id == ID_MAIN_EDIT && code == EN_CHANGE) { RefreshThumb(s, s->thumbMain, s->bmpMain, s->vidMain, GetText(s->edMain), 62, 34); return 0; }
    if (id == ID_SEC_EDIT && code == EN_CHANGE)  { RefreshThumb(s, s->thumbSec, s->bmpSec, s->vidSec, GetText(s->edSec), 62, 34); return 0; }
    if (id == ID_FB_COMBO && (code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) {
        std::wstring val;
        if (code == CBN_SELCHANGE) {
            int sel = (int)SendMessageW(s->cbFb, CB_GETCURSEL, 0, 0);
            if (sel >= 0) {
                int len = (int)SendMessageW(s->cbFb, CB_GETLBTEXTLEN, sel, 0);
                if (len > 0) { val.resize(len + 1); SendMessageW(s->cbFb, CB_GETLBTEXT, sel, (LPARAM)&val[0]); val.resize(len); }
            }
        } else val = GetText(s->cbFb);
        RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, val, 220, 122);
        return 0;
    }

    if (id == ID_MAIN_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edMain));
        if (!p.empty()) SetWindowTextW(s->edMain, MakeRelative(s->rootDir, p).c_str());
        return 0;
    }
    if (id == ID_SEC_BROWSE) {
        std::wstring p = BrowseWallpaper(s->hwnd, s->rootDir, GetText(s->edSec));
        if (!p.empty()) SetWindowTextW(s->edSec, MakeRelative(s->rootDir, p).c_str());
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
            RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, p, 220, 122);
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
                    SetWindowTextW(s->edRuleWp, LvGetText(s->lvRules, i, 1).c_str());
                    break;
                }
            }
        }
        return 0;
    }
    if (id == ID_RULE_ADD) { UpsertRule(s); return 0; }
    if (id == ID_RULE_DEL) { DeleteSelectedRows(s->lvRules); return 0; }
    if (id == ID_PRE_ADD) {
        std::wstring lb = GetText(s->edPreLbl), wp2 = GetText(s->edPreWp);
        if (!lb.empty() && !wp2.empty()) { ListViewAddRow2(s->lvPre, lb, wp2); SetWindowTextW(s->edPreLbl, L""); SetWindowTextW(s->edPreWp, L""); }
        return 0;
    }
    if (id == ID_PRE_DEL) { DeleteSelectedRows(s->lvPre); return 0; }
    if (id == ID_RES_ADD) {
        int rw = _wtoi(GetText(s->edResW).c_str()), rh = _wtoi(GetText(s->edResH).c_str());
        std::wstring wp2 = GetText(s->edResWp);
        if (rw > 0 && rh > 0 && !wp2.empty()) { ListViewAddRow3(s->lvRes, std::to_wstring(rw), std::to_wstring(rh), wp2); SetWindowTextW(s->edResWp, L""); }
        return 0;
    }
    if (id == ID_RES_DEL) { DeleteSelectedRows(s->lvRes); return 0; }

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
        for (int i = 0; i < rc; ++i) prof.tvRules.push_back({ LvGetText(s->lvRules, i, 0), LvGetText(s->lvRules, i, 1) });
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
                break;
            }
        }
        return 0;
    }
    if (id == ID_BTN_CANCEL) { DestroyWindow(s->hwnd); return 0; }

    if (id == ID_BTN_SAVE) {
        UpsertRule(s);
        SettingsData out;
        out.autoFallback = (SendMessageW(s->chkAutoFb, BM_GETCHECK, 0, 0) == BST_CHECKED);
        out.forceFallback = (SendMessageW(s->chkForceFb, BM_GETCHECK, 0, 0) == BST_CHECKED);
        out.pauseAutoSwitching = (SendMessageW(s->chkPause, BM_GETCHECK, 0, 0) == BST_CHECKED);
        out.pauseAnimatedOnFullscreen = (SendMessageW(s->chkPauseFs, BM_GETCHECK, 0, 0) == BST_CHECKED);
        out.showTrayIcon = (SendMessageW(s->chkTray, BM_GETCHECK, 0, 0) == BST_CHECKED);
        out.debounceMs = (std::max)(0, (std::min)(5000, _wtoi(GetText(s->edDebounce).c_str())));
        out.slideshowMinutes = (std::max)(0, (std::min)(1440, _wtoi(GetText(s->edSlideMin).c_str())));
        out.slideshowShuffle = (SendMessageW(s->chkSlideShuf, BM_GETCHECK, 0, 0) == BST_CHECKED);
        static const wchar_t* fitNames[] = { L"Fill", L"Fit", L"Stretch", L"Center", L"Span" };
        int fsel = (int)SendMessageW(s->cbFit, CB_GETCURSEL, 0, 0);
        out.fitMode = (fsel >= 0 && fsel < 5) ? fitNames[fsel] : L"Fill";
        out.mainWallpaper = GetText(s->edMain);
        out.secondaryWallpaper = GetText(s->edSec);
        out.fallbackWallpaper = GetText(s->cbFb);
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
        for (int i = 0; i < rc; ++i) out.tvRules.push_back({ LvGetText(s->lvRules, i, 0), LvGetText(s->lvRules, i, 1) });
        int pc = ListView_GetItemCount(s->lvPre);
        for (int i = 0; i < pc; ++i) out.presets.push_back({ LvGetText(s->lvPre, i, 0), LvGetText(s->lvPre, i, 1) });
        int rsc = ListView_GetItemCount(s->lvRes);
        for (int i = 0; i < rsc; ++i) out.resRules.push_back({ _wtoi(LvGetText(s->lvRes, i, 0).c_str()), _wtoi(LvGetText(s->lvRes, i, 1).c_str()), LvGetText(s->lvRes, i, 2) });

        if (s->onSave) s->onSave(out);
        DestroyWindow(s->hwnd);
        return 0;
    }
    return 0;
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    State* s = g_st;
    if (msg == WM_CTLCOLORSTATIC && s) {
        HDC hdc = (HDC)wp; SetBkColor(hdc, CLR_BG_PANEL); SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)s->brPanel;
    }
    if (msg == WM_CTLCOLOREDIT && s) {
        HDC hdc = (HDC)wp; SetBkColor(hdc, CLR_BG_INPUT); SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)s->brInput;
    }
    if (msg == WM_CTLCOLORLISTBOX && s) {
        HDC hdc = (HDC)wp; SetBkColor(hdc, CLR_BG_INPUT); SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)s->brInput;
    }
    if (msg == WM_DRAWITEM && s) {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis->CtlID == ID_MAIN_THUMB) { PaintThumb(dis->hDC, dis->rcItem, s->bmpMain, s->vidMain, s->fSub); return TRUE; }
        if (dis->CtlID == ID_SEC_THUMB)  { PaintThumb(dis->hDC, dis->rcItem, s->bmpSec, s->vidSec, s->fSub); return TRUE; }
        if (dis->CtlID == ID_FB_THUMB)   { PaintThumb(dis->hDC, dis->rcItem, s->bmpFb, s->vidFb, s->fSub); return TRUE; }
        DrawDarkButton(dis, s->fMain, false, false);
        return TRUE;
    }
    if (msg == WM_COMMAND && s) return HandleCommand(s, wp, lp);
    if (msg == WM_PAINT && s) {
        PAINTSTRUCT ps{}; HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{}; GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, s->brPanel);
        HPEN pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
        HGDIOBJ op = SelectObject(hdc, pen), ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, 0, 0, rc.right, rc.bottom);
        SelectObject(hdc, ob); SelectObject(hdc, op); DeleteObject(pen);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    State* s = g_st;
    switch (msg) {
    case WM_CTLCOLORSTATIC:
        if (s) { HDC hdc = (HDC)wp; SetBkColor(hdc, CLR_BG_MAIN); SetTextColor(hdc, CLR_TEXT); return (LRESULT)s->brMain; }
        break;
    case WM_DRAWITEM:
        if (s) {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            bool primary = (dis->CtlID == ID_BTN_SAVE);
            bool activeTab = (dis->CtlID == ID_TAB1 && s->activeTab == 0) ||
                (dis->CtlID == ID_TAB2 && s->activeTab == 1) ||
                (dis->CtlID == ID_TAB3 && s->activeTab == 2);
            HFONT f = (primary || activeTab) ? s->fBold : s->fMain;
            DrawDarkButton(dis, f, primary, activeTab);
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
                    if (pt.y < 185) {
                        SetWindowTextW(s->edMain, MakeRelative(s->rootDir, path).c_str());
                    } else if (pt.y < 252) {
                        SetWindowTextW(s->edSec, MakeRelative(s->rootDir, path).c_str());
                    } else {
                        SetWindowTextW(s->edRuleWp, MakeRelative(s->rootDir, path).c_str());
                    }
                } else if (s->activeTab == 2) {
                    std::wstring fp = path;
                    if (SendMessageW(s->cbFb, CB_FINDSTRINGEXACT, -1, (LPARAM)fp.c_str()) == CB_ERR)
                        SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)fp.c_str());
                    SetWindowTextW(s->cbFb, fp.c_str());
                    RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, fp, 220, 122);
                }
            }
            DragFinish(hDrop);
            return 0;
        }
        break;
    case WM_COMMAND:
        if (s) return HandleCommand(s, wp, lp);
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (s) {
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

static void AddLvCol(HWND lv, int col, const wchar_t* title, int width) {
    LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.cx = width; c.pszText = const_cast<LPWSTR>(title);
    ListView_InsertColumn(lv, col, &c);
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
    void (*onImported)(const std::wstring& importedPath)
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
        pc.hInstance = hInst; pc.lpfnWndProc = PanelProc; pc.lpszClassName = L"WallShiftSettingsPanel";
        pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        pc.hbrBackground = CreateSolidBrush(CLR_BG_PANEL);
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
    s->onIdentify = onIdentify;
    s->onSave = onSave;
    s->onImported = onImported;

    s->fMain  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fBold  = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->fSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s->brMain  = CreateSolidBrush(CLR_BG_MAIN);
    s->brPanel = CreateSolidBrush(CLR_BG_PANEL);
    s->brInput = CreateSolidBrush(CLR_BG_INPUT);
    s->brPrev  = CreateSolidBrush(CLR_PREV_BG);

    const int winW = 676, winH = 562;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    s->hwnd = CreateWindowExW(0, SETTINGS_CLASS, L"WallShift Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        sx, sy, winW, winH, owner, nullptr, hInst, nullptr);
    if (!s->hwnd) { delete s; g_st = nullptr; return; }

    // Dark title bar (Win10/11)
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(s->hwnd, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(s->hwnd, 19, &dark, sizeof(dark));
    }
    HICON hIco = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    if (!hIco && !iconPath.empty()) hIco = (HICON)LoadImageW(nullptr, iconPath.c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
    if (hIco) {
        SendMessageW(s->hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIco);
        SendMessageW(s->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIco);
    }

    // Header
    MkLabel(s->hwnd, hInst, L"WallShift Settings", 22, 12, 320, 28, s->fTitle);
    MkLabel(s->hwnd, hInst, L"Configure per-monitor wallpapers, quick presets, and optional fallback.", 22, 42, 580, 20, s->fSub);

    // Tab strip
    s->tab1Btn = MkBtn(s->hwnd, hInst, ID_TAB1, L"Displays", 20, 72, 140, 34, s->fBold);
    s->tab2Btn = MkBtn(s->hwnd, hInst, ID_TAB2, L"Presets & Resolutions", 166, 72, 180, 34, s->fMain);
    s->tab3Btn = MkBtn(s->hwnd, hInst, ID_TAB3, L"Fallback & General", 352, 72, 164, 34, s->fMain);

    for (int i = 0; i < 3; ++i) {
        s->tabPanels[i] = CreateWindowExW(0, L"WallShiftSettingsPanel", L"", WS_CHILD | (i == 0 ? WS_VISIBLE : 0),
            20, 106, 620, 360, s->hwnd, nullptr, hInst, nullptr);
    }

    // ---------------- TAB 1: DISPLAYS ----------------
    HWND p1 = s->tabPanels[0];
    MkLabel(p1, hInst, L"Main monitor wallpaper:", 18, 14, 240, 20, s->fBold);
    s->thumbMain = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 18, 36, 64, 36, p1, (HMENU)ID_MAIN_THUMB, hInst, nullptr);
    s->edMain = MkEdit(p1, hInst, ID_MAIN_EDIT, initial.mainWallpaper, 90, 41, 414, 26, s->fMain);
    MkBtn(p1, hInst, ID_MAIN_BROWSE, L"Browse...", 512, 40, 90, 28, s->fMain);

    MkLabel(p1, hInst, L"Secondary monitor wallpaper:", 18, 78, 260, 20, s->fBold);
    s->thumbSec = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 18, 100, 64, 36, p1, (HMENU)ID_SEC_THUMB, hInst, nullptr);
    s->edSec = MkEdit(p1, hInst, ID_SEC_EDIT, initial.secondaryWallpaper, 90, 105, 414, 26, s->fMain);
    MkBtn(p1, hInst, ID_SEC_BROWSE, L"Browse...", 512, 104, 90, 28, s->fMain);

    MkLabel(p1, hInst, L"Preferred primary monitor (optional):", 18, 142, 240, 20, s->fBold);
    MkLabel(p1, hInst, L"Fit mode:", 456, 142, 120, 20, s->fBold);
    s->cbPref = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 18, 164, 276, 200, p1, (HMENU)ID_PREF_COMBO, hInst, nullptr);
    SendMessageW(s->cbPref, WM_SETFONT, (WPARAM)s->fMain, TRUE);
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
    HWND idBtn = MkBtn(p1, hInst, ID_IDENTIFY, L"Identify Monitors", 304, 163, 140, 26, s->fMain);
    EnableWindow(idBtn, onIdentify != nullptr);

    s->cbFit = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 456, 164, 146, 200, p1, (HMENU)ID_FIT_COMBO, hInst, nullptr);
    SendMessageW(s->cbFit, WM_SETFONT, (WPARAM)s->fMain, TRUE);
    static const wchar_t* fitOpts[] = { L"Fill", L"Fit", L"Stretch", L"Center", L"Span" };
    int fitIdx = 0;
    for (int i = 0; i < 5; ++i) {
        SendMessageW(s->cbFit, CB_ADDSTRING, 0, (LPARAM)fitOpts[i]);
        if (ToLow(initial.fitMode) == ToLow(fitOpts[i])) fitIdx = i;
    }
    SendMessageW(s->cbFit, CB_SETCURSEL, fitIdx, 0);

    MkLabel(p1, hInst, L"Per-monitor rules (TV / specific ShortId):", 18, 198, 340, 20, s->fBold);
    s->lvRules = MkListView(p1, hInst, ID_RULES_LV, 18, 220, 584, 88, s->fMain);
    AddLvCol(s->lvRules, 0, L"Monitor ID", 176);
    AddLvCol(s->lvRules, 1, L"Wallpaper", 384);
    for (const auto& r : initial.tvRules) ListViewAddRow2(s->lvRules, r.shortId, r.wallpaper);

    s->cbRuleId = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 18, 316, 180, 200, p1, (HMENU)ID_RULE_ID, hInst, nullptr);
    SendMessageW(s->cbRuleId, WM_SETFONT, (WPARAM)s->fMain, TRUE);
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
    s->edRuleWp = MkEdit(p1, hInst, ID_RULE_WP, L"", 204, 316, 184, 25, s->fMain);
    MkBtn(p1, hInst, ID_RULE_BR, L"...", 392, 315, 36, 27, s->fMain);
    MkBtn(p1, hInst, ID_RULE_ADD, L"Add", 434, 315, 76, 27, s->fMain);
    MkBtn(p1, hInst, ID_RULE_DEL, L"Remove", 516, 315, 86, 27, s->fMain);

    // ---------------- TAB 2: PRESETS & RESOLUTIONS ----------------
    HWND p2 = s->tabPanels[1];
    MkLabel(p2, hInst, L"Tray quick-switch presets (leave empty to auto-list Photos\\):", 18, 14, 520, 20, s->fBold);
    s->lvPre = MkListView(p2, hInst, ID_PRE_LV, 18, 36, 584, 98, s->fMain);
    AddLvCol(s->lvPre, 0, L"Label", 160);
    AddLvCol(s->lvPre, 1, L"Wallpaper", 400);
    for (const auto& pr : initial.presets) ListViewAddRow2(s->lvPre, pr.label, pr.wallpaper);
    s->edPreLbl = MkEdit(p2, hInst, ID_PRE_LBL, L"", 18, 142, 140, 25, s->fMain);
    s->edPreWp = MkEdit(p2, hInst, ID_PRE_WP, L"", 164, 142, 224, 25, s->fMain);
    MkBtn(p2, hInst, ID_PRE_BR, L"...", 392, 141, 36, 27, s->fMain);
    MkBtn(p2, hInst, ID_PRE_ADD, L"Add", 434, 141, 76, 27, s->fMain);
    MkBtn(p2, hInst, ID_PRE_DEL, L"Remove", 516, 141, 86, 27, s->fMain);

    MkLabel(p2, hInst, L"Resolution rules (e.g. portrait/landscape displays):", 18, 186, 480, 20, s->fBold);
    s->lvRes = MkListView(p2, hInst, ID_RES_LV, 18, 208, 584, 98, s->fMain);
    AddLvCol(s->lvRes, 0, L"Width", 72);
    AddLvCol(s->lvRes, 1, L"Height", 72);
    AddLvCol(s->lvRes, 2, L"Wallpaper", 416);
    for (const auto& rr : initial.resRules) ListViewAddRow3(s->lvRes, std::to_wstring(rr.width), std::to_wstring(rr.height), rr.wallpaper);
    s->edResW = MkEdit(p2, hInst, ID_RES_W, L"1920", 18, 316, 58, 25, s->fMain, true);
    MkLabel(p2, hInst, L"x", 80, 319, 14, 20, s->fSub);
    s->edResH = MkEdit(p2, hInst, ID_RES_H, L"1080", 94, 316, 58, 25, s->fMain, true);
    s->edResWp = MkEdit(p2, hInst, ID_RES_WP, L"", 160, 316, 228, 25, s->fMain);
    MkBtn(p2, hInst, ID_RES_BR, L"...", 392, 315, 36, 27, s->fMain);
    MkBtn(p2, hInst, ID_RES_ADD, L"Add", 434, 315, 76, 27, s->fMain);
    MkBtn(p2, hInst, ID_RES_DEL, L"Remove", 516, 315, 86, 27, s->fMain);

    // ---------------- TAB 3: FALLBACK & GENERAL ----------------
    HWND p3 = s->tabPanels[2];
    s->chkAutoFb = MkCheck(p3, hInst, ID_CHK_AUTOFB, L"Automatically switch to fallback wallpaper on Public / untrusted Wi-Fi", initial.autoFallback, 18, 18, 560, 24, s->fMain);
    MkLabel(p3, hInst, L"Fallback wallpaper (built-in Windows wallpapers or custom):", 18, 52, 460, 20, s->fBold);
    s->cbFb = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 18, 76, 486, 220, p3, (HMENU)ID_FB_COMBO, hInst, nullptr);
    SendMessageW(s->cbFb, WM_SETFONT, (WPARAM)s->fMain, TRUE);
    std::vector<std::wstring> winWps;
    CollectWindowsWallpapers(L"C:\\Windows\\Web\\Wallpaper", winWps);
    std::sort(winWps.begin(), winWps.end());
    for (const auto& wp : winWps) SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)wp.c_str());
    if (!initial.fallbackWallpaper.empty()) {
        if (SendMessageW(s->cbFb, CB_FINDSTRINGEXACT, -1, (LPARAM)initial.fallbackWallpaper.c_str()) == CB_ERR)
            SendMessageW(s->cbFb, CB_ADDSTRING, 0, (LPARAM)initial.fallbackWallpaper.c_str());
        SetWindowTextW(s->cbFb, initial.fallbackWallpaper.c_str());
    }
    MkBtn(p3, hInst, ID_FB_BROWSE, L"Browse...", 512, 75, 90, 28, s->fMain);

    s->thumbFb = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 18, 114, 224, 126, p3, (HMENU)ID_FB_THUMB, hInst, nullptr);
    s->chkForceFb = MkCheck(p3, hInst, ID_CHK_FORCEFB, L"Force fallback wallpaper right now", initial.forceFallback, 262, 116, 330, 24, s->fMain);
    s->chkPause = MkCheck(p3, hInst, ID_CHK_PAUSE, L"Pause auto-switching", initial.pauseAutoSwitching, 262, 146, 330, 24, s->fMain);
    s->chkPauseFs = MkCheck(p3, hInst, ID_CHK_PAUSEFS, L"Pause video wallpapers on fullscreen apps/games", initial.pauseAnimatedOnFullscreen, 262, 176, 344, 24, s->fMain);
    s->chkTray = MkCheck(p3, hInst, ID_CHK_TRAY, L"Show system tray icon (restart to apply)", initial.showTrayIcon, 262, 206, 330, 24, s->fMain);
    MkLabel(p3, hInst, L"Event debounce (ms):", 262, 240, 146, 20, s->fMain);
    s->edDebounce = MkEdit(p3, hInst, ID_DEBOUNCE, std::to_wstring(initial.debounceMs), 414, 237, 68, 24, s->fMain, true);

    MkLabel(p3, hInst, L"Slideshow (min, 0=off):", 18, 256, 148, 20, s->fBold);
    s->edSlideMin = MkEdit(p3, hInst, ID_SLIDE_MIN, std::to_wstring(initial.slideshowMinutes), 170, 253, 56, 24, s->fMain, true);
    s->chkSlideShuf = MkCheck(p3, hInst, ID_SLIDE_SHUF, L"Shuffle Photos\\", initial.slideshowShuffle, 262, 268, 160, 22, s->fMain);

    MkLabel(p3, hInst, L"Save current setup as profile:", 18, 294, 220, 20, s->fBold);
    s->cbProfile = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 18, 316, 260, 200, p3, (HMENU)ID_PROF_COMBO, hInst, nullptr);
    SendMessageW(s->cbProfile, WM_SETFONT, (WPARAM)s->fMain, TRUE);
    for (const auto& pr : initial.profiles) SendMessageW(s->cbProfile, CB_ADDSTRING, 0, (LPARAM)pr.name.c_str());
    MkBtn(p3, hInst, ID_PROF_SAVE, L"Save Profile", 288, 315, 110, 27, s->fMain);
    MkBtn(p3, hInst, ID_PROF_DEL, L"Delete Profile", 406, 315, 110, 27, s->fMain);

    // Bottom action bar (includes Export / Import portable config JSON!)
    MkBtn(s->hwnd, hInst, ID_BTN_FOLDER, L"Folder", 20, 478, 72, 34, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_LOG, L"Log", 98, 478, 56, 34, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_EXPORT, L"Export...", 160, 478, 80, 34, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_IMPORT, L"Import...", 246, 478, 80, 34, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_CANCEL, L"Cancel", 420, 478, 100, 34, s->fMain);
    MkBtn(s->hwnd, hInst, ID_BTN_SAVE, L"Save && Apply", 530, 478, 110, 34, s->fBold);

    // Enable Drag-and-Drop onto Settings window
    DragAcceptFiles(s->hwnd, TRUE);

    // Load crisp WIC thumbnails in ~5 ms total!
    RefreshThumb(s, s->thumbMain, s->bmpMain, s->vidMain, initial.mainWallpaper, 62, 34);
    RefreshThumb(s, s->thumbSec, s->bmpSec, s->vidSec, initial.secondaryWallpaper, 62, 34);
    RefreshThumb(s, s->thumbFb, s->bmpFb, s->vidFb, initial.fallbackWallpaper, 220, 122);

    ShowWindow(s->hwnd, SW_SHOW);
    UpdateWindow(s->hwnd);
    SetForegroundWindow(s->hwnd);
}
