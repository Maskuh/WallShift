// ============================================================
// WallShiftVideo.cpp
// Ultra-lightweight native Win32/D3D11/MediaFoundation video wallpaper host.
// Zero .NET, zero WPF, zero PowerShell, zero external codecs or runtimes.
// Renders muted looping videos (.mp4/.mov/.wmv/.m4v) directly on GPU VRAM
// behind desktop icons on Windows 10/11 23H2 & Windows 11 24H2/25H2 (26100+).
//
// Daemon pipe mode (stdin UTF-8 lines):
//   SET|<monitorId>|<left>|<top>|<width>|<height>|<filePath>
//   STOP|<monitorId>
//   STOPALL
//   PAUSEFS|<0|1>
//   EXIT
//
// Standalone mode:
//   WallShiftVideo.exe --file "C:\path\video.mp4" --rect 0,0,1600,900
// ============================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <mferror.h>
#include <oleauto.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")

static const wchar_t* HOST_CLASS_NAME = L"WallShiftVideoHostWnd";
static const UINT WM_WS_COMMAND = WM_APP + 101;
static const UINT_PTR TIMER_RENDER = 1;
static const UINT_PTR TIMER_FULLSCREEN = 2;
static const UINT_PTR TIMER_TRIM = 3;

static const UINT MSG_SPAWN_WORKERW = 0x052C;

// ------------------------------------------------------------
// Globals
// ------------------------------------------------------------
static HINSTANCE g_hInst = nullptr;
static HWND g_msgHwnd = nullptr;
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static IMFDXGIDeviceManager* g_dxgiManager = nullptr;
static UINT g_dxgiResetToken = 0;
static bool g_pauseOnFullscreen = true;
static bool g_timerRunning = false;
static bool g_standaloneMode = false;

static std::mutex g_cmdMutex;
static std::queue<std::wstring> g_cmdQueue;
static std::atomic<bool> g_exiting(false);

// ------------------------------------------------------------
// Helpers
// ------------------------------------------------------------
template <typename T>
static void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

static std::vector<std::wstring> SplitPipe(const std::wstring& line) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (true) {
        size_t pos = line.find(L'|', start);
        if (pos == std::wstring::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

static std::wstring FilePathToFileUrl(const std::wstring& path) {
    wchar_t buf[2048];
    DWORD len = 2048;
    if (SUCCEEDED(UrlCreateFromPathW(path.c_str(), buf, &len, 0))) {
        return std::wstring(buf);
    }
    std::wstring fallback = L"file:///";
    for (wchar_t c : path) {
        fallback.push_back(c == L'\\' ? L'/' : c);
    }
    return fallback;
}

static HWND GetDesktopBackgroundHost() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;

    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, MSG_SPAWN_WORKERW, 0xD, 0x1, SMTO_NORMAL, 1000, &result);

    // 1. Classic Windows 10 / Windows 11 23H2 sibling WorkerW behind SHELLDLL_DefView
    HWND workerw = nullptr;
    struct FindData { HWND found; } fd{ nullptr };
    EnumWindows([](HWND topHandle, LPARAM lp) -> BOOL {
        HWND defView = FindWindowExW(topHandle, nullptr, L"SHELLDLL_DefView", nullptr);
        if (defView) {
            HWND next = FindWindowExW(nullptr, topHandle, L"WorkerW", nullptr);
            if (next) {
                reinterpret_cast<FindData*>(lp)->found = next;
                return FALSE;
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&fd));
    workerw = fd.found;
    if (workerw) return workerw;

    // 2. Windows 11 24H2 / 25H2 (26100+): SHELLDLL_DefView and WorkerW are children of Progman
    HWND directDefView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (directDefView) {
        HWND childWorker = FindWindowExW(progman, directDefView, L"WorkerW", nullptr);
        if (childWorker) return childWorker;
    }

    return progman;
}

static bool IsForegroundFullscreenOnRect(int left, int top, int right, int bottom) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;

    wchar_t cls[128] = { 0 };
    GetClassNameW(fg, cls, 127);
    if (wcscmp(cls, L"Progman") == 0 ||
        wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(cls, HOST_CLASS_NAME) == 0) {
        return false;
    }

    RECT r{};
    if (!GetWindowRect(fg, &r)) return false;
    return (r.left <= left + 2) && (r.top <= top + 2) && (r.right >= right - 2) && (r.bottom >= bottom - 2);
}

// ------------------------------------------------------------
// Minimal IMFMediaEngineNotify callback
// ------------------------------------------------------------
class MediaNotify : public IMFMediaEngineNotify {
public:
    MediaNotify() : m_refs(1), m_ready(false), m_error(false) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_refs); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&m_refs);
        if (r == 0) delete this;
        return r;
    }

    STDMETHODIMP EventNotify(DWORD evt, DWORD_PTR param1, DWORD param2) override {
        (void)param1; (void)param2;
        if (evt == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA || evt == MF_MEDIA_ENGINE_EVENT_CANPLAY) {
            m_ready = true;
        } else if (evt == MF_MEDIA_ENGINE_EVENT_ERROR) {
            m_error = true;
        }
        return S_OK;
    }

    bool IsReady() const { return m_ready.load(); }
    bool HasError() const { return m_error.load(); }

private:
    volatile LONG m_refs;
    std::atomic<bool> m_ready;
    std::atomic<bool> m_error;
};

// ------------------------------------------------------------
// Per-monitor GPU video host
// ------------------------------------------------------------
struct MonitorHost {
    std::wstring monitorId;
    std::wstring filePath;
    int left = 0, top = 0, width = 0, height = 0;
    HWND hwnd = nullptr;
    IDXGISwapChain1* swapChain = nullptr;
    IMFMediaEngine* engine = nullptr;
    MediaNotify* notify = nullptr;
    bool paused = false;
    bool hasVideoSize = false;
    DWORD videoW = 0, videoH = 0;

    ~MonitorHost() { Close(); }

    void Close() {
        if (engine) {
            engine->Pause();
            engine->Shutdown();
            SafeRelease(engine);
        }
        SafeRelease(notify);
        SafeRelease(swapChain);
        if (hwnd) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }

    bool Open(const std::wstring& id, const std::wstring& path, int l, int t, int w, int h) {
        monitorId = id;
        filePath = path;
        left = l; top = t; width = w; height = h;
        if (w <= 0 || h <= 0) return false;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

        HWND parent = GetDesktopBackgroundHost();
        if (!parent) return false;

        POINT pt{ l, t };
        ScreenToClient(parent, &pt);

        hwnd = CreateWindowExW(
            WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            HOST_CLASS_NAME,
            L"WallShiftVideo",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            pt.x, pt.y, w, h,
            parent, nullptr, g_hInst, nullptr
        );
        if (!hwnd) return false;
        SetWindowPos(hwnd, HWND_TOP, pt.x, pt.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);

        // Create minimal GPU swapchain attached directly to our WorkerW child HWND
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;
        HRESULT hr = g_device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice);
        if (SUCCEEDED(hr)) hr = dxgiDevice->GetAdapter(&adapter);
        if (SUCCEEDED(hr)) hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);

        if (SUCCEEDED(hr)) {
            DXGI_SWAP_CHAIN_DESC1 scd{};
            scd.Width = (UINT)w;
            scd.Height = (UINT)h;
            scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            scd.SampleDesc.Count = 1;
            scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scd.BufferCount = 2;
            scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            scd.Scaling = DXGI_SCALING_STRETCH;
            hr = factory->CreateSwapChainForHwnd(g_device, hwnd, &scd, nullptr, nullptr, &swapChain);
            if (FAILED(hr)) {
                // Fallback for older drivers / remote virtual displays
                scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
                scd.BufferCount = 1;
                hr = factory->CreateSwapChainForHwnd(g_device, hwnd, &scd, nullptr, nullptr, &swapChain);
            }
        }
        SafeRelease(factory);
        SafeRelease(adapter);
        SafeRelease(dxgiDevice);
        if (FAILED(hr) || !swapChain) {
            Close();
            return false;
        }

        // Create Windows Media Foundation IMFMediaEngine (hardware D3D11 decode!)
        IMFMediaEngineClassFactory* cf = nullptr;
        IMFAttributes* attrs = nullptr;
        notify = new MediaNotify();

        hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cf));
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attrs, 4);
        if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, static_cast<IMFMediaEngineNotify*>(notify));
        if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, g_dxgiManager);
        if (SUCCEEDED(hr)) hr = attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
        if (SUCCEEDED(hr)) hr = cf->CreateInstance(0, attrs, &engine);
        SafeRelease(attrs);
        SafeRelease(cf);

        if (FAILED(hr) || !engine) {
            Close();
            return false;
        }

        engine->SetMuted(TRUE);
        engine->SetVolume(0.0);
        engine->SetLoop(TRUE);
        engine->SetAutoPlay(TRUE);

        std::wstring url = FilePathToFileUrl(path);
        BSTR bstr = SysAllocString(url.c_str());
        hr = engine->SetSource(bstr);
        SysFreeString(bstr);
        if (FAILED(hr)) {
            Close();
            return false;
        }
        engine->Play();
        paused = false;
        return true;
    }

    void RenderIfReady() {
        if (!engine || !swapChain || paused || !notify || notify->HasError() || !notify->IsReady()) return;

        LONGLONG pts = 0;
        if (engine->OnVideoStreamTick(&pts) != S_OK) return;

        if (!hasVideoSize) {
            DWORD vw = 0, vh = 0;
            if (SUCCEEDED(engine->GetNativeVideoSize(&vw, &vh)) && vw > 0 && vh > 0) {
                videoW = vw;
                videoH = vh;
                hasVideoSize = true;
            }
        }

        ID3D11Texture2D* backBuf = nullptr;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuf))) || !backBuf) return;

        // Aspect-ratio-preserving cover crop (UniformToFill)
        MFVideoNormalizedRect srcRect{ 0.0f, 0.0f, 1.0f, 1.0f };
        if (hasVideoSize && videoW > 0 && videoH > 0 && width > 0 && height > 0) {
            double va = (double)videoW / (double)videoH;
            double ma = (double)width / (double)height;
            if (va > ma) {
                float frac = (float)(ma / va);
                float pad = (1.0f - frac) * 0.5f;
                srcRect.left = pad;
                srcRect.right = 1.0f - pad;
            } else if (va < ma) {
                float frac = (float)(va / ma);
                float pad = (1.0f - frac) * 0.5f;
                srcRect.top = pad;
                srcRect.bottom = 1.0f - pad;
            }
        }

        RECT dstRect{ 0, 0, width, height };
        MFARGB border{ 0, 0, 0, 255 };
        if (SUCCEEDED(engine->TransferVideoFrame(backBuf, &srcRect, &dstRect, &border))) {
            swapChain->Present(0, 0);
        }
        SafeRelease(backBuf);
    }

    void UpdateFullscreenPause(bool enabled) {
        if (!engine) return;
        bool shouldPause = enabled && IsForegroundFullscreenOnRect(left, top, left + width, top + height);
        if (shouldPause && !paused) {
            engine->Pause();
            paused = true;
        } else if (!shouldPause && paused) {
            engine->Play();
            paused = false;
        }
    }
};

static std::map<std::wstring, MonitorHost*> g_hosts;

static void SyncTimers() {
    bool anyActive = false;
    for (auto& kv : g_hosts) {
        if (!kv.second->paused && kv.second->notify && !kv.second->notify->HasError()) { anyActive = true; break; }
    }
    if (anyActive && !g_timerRunning) {
        SetTimer(g_msgHwnd, TIMER_RENDER, 16, nullptr);
        g_timerRunning = true;
    } else if (!anyActive && g_timerRunning) {
        KillTimer(g_msgHwnd, TIMER_RENDER);
        g_timerRunning = false;
    }
}

static void TrimWorkingSet() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static void StopAllHosts() {
    for (auto& kv : g_hosts) {
        delete kv.second;
    }
    g_hosts.clear();
    SyncTimers();
    TrimWorkingSet();
}

static void HandleCommand(const std::wstring& line) {
    if (line.empty()) return;
    auto parts = SplitPipe(line);
    const std::wstring& cmd = parts[0];

    if (cmd == L"SET" && parts.size() >= 7) {
        const std::wstring& id = parts[1];
        int l = _wtoi(parts[2].c_str());
        int t = _wtoi(parts[3].c_str());
        int w = _wtoi(parts[4].c_str());
        int h = _wtoi(parts[5].c_str());
        // Rejoin in case path somehow contained '|'
        std::wstring path = parts[6];
        for (size_t i = 7; i < parts.size(); ++i) { path += L"|"; path += parts[i]; }

        auto it = g_hosts.find(id);
        if (it != g_hosts.end()) {
            MonitorHost* ex = it->second;
            if (ex->filePath == path && ex->left == l && ex->top == t && ex->width == w && ex->height == h) {
                return;
            }
            delete ex;
            g_hosts.erase(it);
        }

        MonitorHost* host = new MonitorHost();
        if (host->Open(id, path, l, t, w, h)) {
            g_hosts[id] = host;
            // Trim cold one-time MF/GPU-driver init pages after playback begins
            SetTimer(g_msgHwnd, TIMER_TRIM, 2500, nullptr);
        } else {
            delete host;
        }
        SyncTimers();
    }
    else if (cmd == L"STOP" && parts.size() >= 2) {
        auto it = g_hosts.find(parts[1]);
        if (it != g_hosts.end()) {
            delete it->second;
            g_hosts.erase(it);
        }
        SyncTimers();
    }
    else if (cmd == L"STOPALL") {
        StopAllHosts();
    }
    else if (cmd == L"PAUSEFS" && parts.size() >= 2) {
        g_pauseOnFullscreen = (parts[1] != L"0");
        for (auto& kv : g_hosts) {
            kv.second->UpdateFullscreenPause(g_pauseOnFullscreen);
        }
        SyncTimers();
    }
    else if (cmd == L"EXIT") {
        g_exiting = true;
        StopAllHosts();
        PostQuitMessage(0);
    }
}

static void EnqueueCommand(const std::wstring& cmd) {
    {
        std::lock_guard<std::mutex> lock(g_cmdMutex);
        g_cmdQueue.push(cmd);
    }
    if (g_msgHwnd) PostMessageW(g_msgHwnd, WM_WS_COMMAND, 0, 0);
}

static bool InitD3DAndMF() {
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) return false;

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL chosen{};
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 4, D3D11_SDK_VERSION, &g_device, &chosen, &g_context);
    if (FAILED(hr)) {
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 4, D3D11_SDK_VERSION, &g_device, &chosen, &g_context);
    }
    if (FAILED(hr) || !g_device) return false;

    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(g_device->QueryInterface(__uuidof(ID3D10Multithread), (void**)&mt)) && mt) {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }

    hr = MFCreateDXGIDeviceManager(&g_dxgiResetToken, &g_dxgiManager);
    if (FAILED(hr)) return false;
    hr = g_dxgiManager->ResetDevice(g_device, g_dxgiResetToken);
    if (FAILED(hr)) return false;

    return true;
}

static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK MsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_WS_COMMAND: {
        std::vector<std::wstring> batch;
        {
            std::lock_guard<std::mutex> lock(g_cmdMutex);
            while (!g_cmdQueue.empty()) {
                batch.push_back(std::move(g_cmdQueue.front()));
                g_cmdQueue.pop();
            }
        }
        for (const auto& line : batch) {
            HandleCommand(line);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_RENDER) {
            bool removedFailed = false;
            for (auto it = g_hosts.begin(); it != g_hosts.end();) {
                if (it->second->notify && it->second->notify->HasError()) {
                    delete it->second;
                    it = g_hosts.erase(it);
                    removedFailed = true;
                } else {
                    it->second->RenderIfReady();
                    ++it;
                }
            }
            if (removedFailed) {
                SyncTimers();
                TrimWorkingSet();
            }
        } else if (wp == TIMER_FULLSCREEN) {
            if (!g_hosts.empty()) {
                bool pausedAny = false;
                for (auto& kv : g_hosts) {
                    bool was = kv.second->paused;
                    kv.second->UpdateFullscreenPause(g_pauseOnFullscreen);
                    if (!was && kv.second->paused) pausedAny = true;
                }
                SyncTimers();
                if (pausedAny) TrimWorkingSet();
            }
        } else if (wp == TIMER_TRIM) {
            KillTimer(hwnd, TIMER_TRIM);
            TrimWorkingSet();
        }
        return 0;
    case WM_DESTROY:
        StopAllHosts();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void StdinReaderThread() {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (!hIn || hIn == INVALID_HANDLE_VALUE) return;

    std::string pending;
    char buf[4096];
    DWORD bytesRead = 0;
    while (!g_exiting.load()) {
        if (!ReadFile(hIn, buf, sizeof(buf), &bytesRead, nullptr) || bytesRead == 0) {
            break;
        }
        pending.append(buf, bytesRead);
        size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) {
                EnqueueCommand(Utf8ToWide(line));
            }
        }
    }
    if (!g_exiting.load()) {
        EnqueueCommand(L"EXIT");
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    g_hInst = hInst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (!InitD3DAndMF()) {
        MFShutdown();
        CoUninitialize();
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInst;
    wc.lpfnWndProc = HostWndProc;
    wc.lpszClassName = HOST_CLASS_NAME;
    RegisterClassExW(&wc);

    WNDCLASSEXW mc{};
    mc.cbSize = sizeof(mc);
    mc.hInstance = hInst;
    mc.lpfnWndProc = MsgWndProc;
    mc.lpszClassName = L"WallShiftVideoMsgWnd";
    RegisterClassExW(&mc);

    g_msgHwnd = CreateWindowExW(0, mc.lpszClassName, L"WallShiftVideoMsg", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr);
    SetTimer(g_msgHwnd, TIMER_FULLSCREEN, 1000, nullptr);

    // Parse optional standalone CLI flags: --file "..." --rect x,y,w,h
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring cliFile;
    int cx = 0, cy = 0, cw = GetSystemMetrics(SM_CXSCREEN), ch = GetSystemMetrics(SM_CYSCREEN);
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--file") == 0 && i + 1 < argc) {
            cliFile = argv[++i];
        } else if (wcscmp(argv[i], L"--rect") == 0 && i + 1 < argc) {
            swscanf_s(argv[++i], L"%d,%d,%d,%d", &cx, &cy, &cw, &ch);
        } else if (wcscmp(argv[i], L"--no-pause-fs") == 0) {
            g_pauseOnFullscreen = false;
        }
    }
    if (argv) LocalFree(argv);

    std::thread reader;
    if (!cliFile.empty()) {
        g_standaloneMode = true;
        wchar_t cmd[2560];
        swprintf_s(cmd, L"SET|STANDALONE|%d|%d|%d|%d|%s", cx, cy, cw, ch, cliFile.c_str());
        HandleCommand(cmd);
    } else {
        reader = std::thread(StdinReaderThread);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_exiting = true;
    StopAllHosts();
    if (g_msgHwnd) {
        KillTimer(g_msgHwnd, TIMER_RENDER);
        KillTimer(g_msgHwnd, TIMER_FULLSCREEN);
        KillTimer(g_msgHwnd, TIMER_TRIM);
        DestroyWindow(g_msgHwnd);
        g_msgHwnd = nullptr;
    }
    if (reader.joinable()) reader.detach();

    SafeRelease(g_dxgiManager);
    SafeRelease(g_context);
    SafeRelease(g_device);
    MFShutdown();
    CoUninitialize();
    return 0;
}
