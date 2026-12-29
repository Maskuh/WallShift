# ============================================================
# AnimatedWallpaper.ps1
# Ultra-lightweight per-monitor animated wallpaper host (.mp4/.mov/.wmv/.m4v/.gif)
# Prefers native C++ D3D11 + MediaFoundation WallShiftVideo.exe (~10 MB RAM, zero WPF/.NET!).
# Falls back to built-in WinForms PictureBox (.gif) or WPF MediaElement (only if native exe is missing).
# Supports both Windows 10/11 23H2 sibling WorkerW and Windows 11 24H2/25H2 child WorkerW.
# ============================================================

function Get-NativeVideoHostPath {
    $candidates = @(
        (Join-Path $ScriptDir 'WallShiftVideo.exe'),
        (Join-Path $ScriptDir 'bin\WallShiftVideo.exe')
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c) { return $c }
    }
    return $null
}

$script:NativeVideoProc = $null
$script:NativeVideoStdin = $null
$script:NativeVideoPauseFs = $null

function Start-NativeVideoDaemon {
    if ($null -ne $script:NativeVideoProc -and -not $script:NativeVideoProc.HasExited) { return $true }
    $exe = Get-NativeVideoHostPath
    if (-not $exe) { return $false }

    try {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $exe
        $psi.UseShellExecute = $false
        $psi.RedirectStandardInput = $true
        $psi.CreateNoWindow = $true
        $psi.StandardInputEncoding = New-Object System.Text.UTF8Encoding($false)
    } catch {
        # PowerShell 5.1 ProcessStartInfo lacks StandardInputEncoding on older builds; use raw UTF-8 stream
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $exe
        $psi.UseShellExecute = $false
        $psi.RedirectStandardInput = $true
        $psi.CreateNoWindow = $true
    }

    $proc = [System.Diagnostics.Process]::Start($psi)
    if ($null -eq $proc) { return $false }
    $script:NativeVideoProc = $proc
    $script:NativeVideoStdin = New-Object System.IO.StreamWriter($proc.StandardInput.BaseStream, (New-Object System.Text.UTF8Encoding($false)))
    $script:NativeVideoStdin.AutoFlush = $true
    $script:NativeVideoPauseFs = $null
    return $true
}

function Send-NativeVideoCommand {
    param([Parameter(Mandatory = $true)][string]$CommandLine)
    if ($null -eq $script:NativeVideoProc -or $script:NativeVideoProc.HasExited) { return $false }
    if ($null -eq $script:NativeVideoStdin) { return $false }
    try {
        $script:NativeVideoStdin.WriteLine($CommandLine)
        return $true
    } catch {
        return $false
    }
}

function Stop-NativeVideoDaemon {
    if ($null -ne $script:NativeVideoProc) {
        try {
            if (-not $script:NativeVideoProc.HasExited) {
                [void](Send-NativeVideoCommand -CommandLine 'EXIT')
                if (-not $script:NativeVideoProc.WaitForExit(1500)) {
                    $script:NativeVideoProc.Kill()
                }
            }
        } catch {}
        try { if ($null -ne $script:NativeVideoStdin) { $script:NativeVideoStdin.Dispose() } } catch {}
        try { $script:NativeVideoProc.Dispose() } catch {}
        $script:NativeVideoStdin = $null
        $script:NativeVideoProc = $null
        $script:NativeVideoPauseFs = $null
    }
}

function Initialize-AnimatedWallpaperInterop {
    param([switch]$IncludeWpf)
    if ($IncludeWpf) {
        Add-Type -AssemblyName PresentationFramework
        Add-Type -AssemblyName PresentationCore
        Add-Type -AssemblyName WindowsBase
    }
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing

    if ('WallShiftAnimatedInterop' -as [type]) { return }

    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class WallShiftAnimatedInterop
{
    private const uint SMTO_NORMAL = 0x0000;
    private const uint MSG_SPAWN_WORKERW = 0x052C;
    public const int GWL_STYLE = -16;
    public const int WS_CHILD = 0x40000000;
    public const int WS_VISIBLE = 0x10000000;
    public const int WS_POPUP = unchecked((int)0x80000000);
    public const int WS_CAPTION = 0x00C00000;
    public const int WS_THICKFRAME = 0x00040000;
    public const uint SWP_NOZORDER = 0x0004;
    public const uint SWP_NOACTIVATE = 0x0010;
    public const uint SWP_FRAMECHANGED = 0x0020;

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct POINT
    {
        public int X;
        public int Y;
    }

    private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string lpClassName, string lpWindowName);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindowEx(IntPtr hwndParent, IntPtr hwndChildAfter, string lpszClass, string lpszWindow);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam, uint fuFlags, uint uTimeout, out IntPtr lpdwResult);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern IntPtr SetParent(IntPtr hWndChild, IntPtr hWndNewParent);

    [DllImport("user32.dll")]
    public static extern int GetWindowLong(IntPtr hWnd, int nIndex);

    [DllImport("user32.dll")]
    public static extern int SetWindowLong(IntPtr hWnd, int nIndex, int dwNewLong);

    [DllImport("user32.dll")]
    public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);

    [DllImport("user32.dll")]
    public static extern bool ScreenToClient(IntPtr hWnd, ref POINT lpPoint);

    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(IntPtr hWnd, StringBuilder lpClassName, int nMaxCount);

    public static IntPtr GetDesktopBackgroundHost()
    {
        IntPtr progman = FindWindow("Progman", null);
        if (progman == IntPtr.Zero) return IntPtr.Zero;

        IntPtr dummy;
        SendMessageTimeout(progman, MSG_SPAWN_WORKERW, new IntPtr(0xD), new IntPtr(0x1), SMTO_NORMAL, 1000, out dummy);

        // 1. Classic Windows 10 / Windows 11 23H2: sibling WorkerW behind the WorkerW holding SHELLDLL_DefView
        IntPtr workerw = IntPtr.Zero;
        EnumWindows(delegate(IntPtr topHandle, IntPtr lParam)
        {
            IntPtr defView = FindWindowEx(topHandle, IntPtr.Zero, "SHELLDLL_DefView", null);
            if (defView != IntPtr.Zero)
            {
                IntPtr next = FindWindowEx(IntPtr.Zero, topHandle, "WorkerW", null);
                if (next != IntPtr.Zero)
                {
                    workerw = next;
                    return false;
                }
            }
            return true;
        }, IntPtr.Zero);

        if (workerw != IntPtr.Zero) return workerw;

        // 2. Windows 11 24H2 / 25H2 (26100+): SHELLDLL_DefView and WorkerW are both children of Progman
        IntPtr directDefView = FindWindowEx(progman, IntPtr.Zero, "SHELLDLL_DefView", null);
        if (directDefView != IntPtr.Zero)
        {
            IntPtr childWorker = FindWindowEx(progman, directDefView, "WorkerW", null);
            if (childWorker != IntPtr.Zero) return childWorker;
        }

        return progman;
    }

    public static bool IsChildWorkerWMode()
    {
        IntPtr progman = FindWindow("Progman", null);
        if (progman == IntPtr.Zero) return false;
        IntPtr directDefView = FindWindowEx(progman, IntPtr.Zero, "SHELLDLL_DefView", null);
        if (directDefView == IntPtr.Zero) return false;
        return FindWindowEx(progman, directDefView, "WorkerW", null) != IntPtr.Zero;
    }

    public static void AttachBehindIcons(IntPtr hostHwnd, int screenLeft, int screenTop, int width, int height)
    {
        IntPtr parent = GetDesktopBackgroundHost();
        if (parent == IntPtr.Zero || hostHwnd == IntPtr.Zero) return;

        int style = GetWindowLong(hostHwnd, GWL_STYLE);
        style &= ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME);
        style |= WS_CHILD | WS_VISIBLE;
        SetWindowLong(hostHwnd, GWL_STYLE, style);
        SetParent(hostHwnd, parent);

        POINT pt = new POINT { X = screenLeft, Y = screenTop };
        ScreenToClient(parent, ref pt);
        SetWindowPos(hostHwnd, IntPtr.Zero, pt.X, pt.Y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    public static bool IsForegroundFullscreenOnRect(int left, int top, int right, int bottom)
    {
        IntPtr fg = GetForegroundWindow();
        if (fg == IntPtr.Zero) return false;

        StringBuilder sb = new StringBuilder(128);
        GetClassName(fg, sb, 128);
        string cls = sb.ToString();
        if (cls == "Progman" || cls == "WorkerW" || cls == "Shell_TrayWnd" || cls == "Shell_SecondaryTrayWnd")
            return false;

        RECT r;
        if (!GetWindowRect(fg, out r)) return false;

        int monW = right - left;
        int monH = bottom - top;
        if (monW <= 0 || monH <= 0) return false;

        bool covers = (r.Left <= left + 2) && (r.Top <= top + 2) && (r.Right >= right - 2) && (r.Bottom >= bottom - 2);
        return covers;
    }
}
'@
}

$script:AnimatedExtensions = @('.mp4', '.mov', '.wmv', '.m4v', '.gif')
$script:AnimatedHosts = @{}

function Test-IsAnimatedWallpaper {
    param([AllowEmptyString()][string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    $ext = [System.IO.Path]::GetExtension($Path).ToLowerInvariant()
    return ($script:AnimatedExtensions -contains $ext)
}

function Stop-WallShiftAnimatedHost {
    param([Parameter(Mandatory = $true)][string]$MonitorId)
    if (-not $script:AnimatedHosts.ContainsKey($MonitorId)) { return }
    $entry = $script:AnimatedHosts[$MonitorId]
    $script:AnimatedHosts.Remove($MonitorId)
    try {
        if ($entry.Type -eq 'native-video') {
            [void](Send-NativeVideoCommand -CommandLine "STOP|$MonitorId")
            $hasNativeLeft = @($script:AnimatedHosts.Values | Where-Object { $_.Type -eq 'native-video' }).Count -gt 0
            if (-not $hasNativeLeft) { Stop-NativeVideoDaemon }
        }
        elseif ($entry.Type -eq 'video') {
            if ($null -ne $entry.Media) {
                $entry.Media.Stop()
                $entry.Media.Close()
                $entry.Media.Source = $null
            }
            if ($null -ne $entry.Window) { $entry.Window.Close() }
        }
        elseif ($entry.Type -eq 'gif') {
            if ($null -ne $entry.PictureBox -and $null -ne $entry.PictureBox.Image) {
                $img = $entry.PictureBox.Image
                $entry.PictureBox.Image = $null
                $img.Dispose()
            }
            if ($null -ne $entry.Form) { $entry.Form.Close(); $entry.Form.Dispose() }
        }
    } catch {}
}

function Stop-AllWallShiftAnimatedHosts {
    $keys = @($script:AnimatedHosts.Keys)
    foreach ($k in $keys) {
        Stop-WallShiftAnimatedHost -MonitorId $k
    }
    Stop-NativeVideoDaemon
}

function Set-WallShiftAnimatedWallpaper {
    param(
        [Parameter(Mandatory = $true)][string]$MonitorId,
        [Parameter(Mandatory = $true)][string]$FilePath,
        [Parameter(Mandatory = $true)][int]$Left,
        [Parameter(Mandatory = $true)][int]$Top,
        [Parameter(Mandatory = $true)][int]$Width,
        [Parameter(Mandatory = $true)][int]$Height
    )

    if (-not (Test-Path -LiteralPath $FilePath)) { return $false }

    # Reuse existing host if file & bounds are identical
    if ($script:AnimatedHosts.ContainsKey($MonitorId)) {
        $ex = $script:AnimatedHosts[$MonitorId]
        if ($ex.Path -eq $FilePath -and $ex.Left -eq $Left -and $ex.Top -eq $Top -and $ex.Width -eq $Width -and $ex.Height -eq $Height) {
            if ($ex.Type -ne 'native-video' -or ($null -ne $script:NativeVideoProc -and -not $script:NativeVideoProc.HasExited)) {
                return $true
            }
        }
        Stop-WallShiftAnimatedHost -MonitorId $MonitorId
    }

    $ext = [System.IO.Path]::GetExtension($FilePath).ToLowerInvariant()
    if ($ext -eq '.gif') {
        Initialize-AnimatedWallpaperInterop
        $form = New-Object System.Windows.Forms.Form
        $form.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
        $form.ShowInTaskbar = $false
        $form.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
        $form.BackColor = [System.Drawing.Color]::Black
        $form.Bounds = New-Object System.Drawing.Rectangle($Left, $Top, $Width, $Height)

        $pb = New-Object System.Windows.Forms.PictureBox
        $pb.Dock = [System.Windows.Forms.DockStyle]::Fill
        $pb.SizeMode = [System.Windows.Forms.PictureBoxSizeMode]::Zoom
        $pb.BackColor = [System.Drawing.Color]::Black
        $pb.Image = [System.Drawing.Image]::FromFile($FilePath)
        $form.Controls.Add($pb)

        $form.Show()
        [WallShiftAnimatedInterop]::AttachBehindIcons($form.Handle, $Left, $Top, $Width, $Height)

        $script:AnimatedHosts[$MonitorId] = @{
            Type       = 'gif'
            Path       = $FilePath
            Left       = $Left
            Top        = $Top
            Width      = $Width
            Height     = $Height
            Right      = ($Left + $Width)
            Bottom     = ($Top + $Height)
            Form       = $form
            PictureBox = $pb
            Paused     = $false
        }
        return $true
    }
    else {
        # Prefer ultra-lightweight native C++ D3D11 + MediaFoundation host (~10 MB RAM, zero WPF!)
        if (Start-NativeVideoDaemon) {
            $cmd = "SET|$MonitorId|$Left|$Top|$Width|$Height|$FilePath"
            if (Send-NativeVideoCommand -CommandLine $cmd) {
                $script:AnimatedHosts[$MonitorId] = @{
                    Type   = 'native-video'
                    Path   = $FilePath
                    Left   = $Left
                    Top    = $Top
                    Width  = $Width
                    Height = $Height
                    Right  = ($Left + $Width)
                    Bottom = ($Top + $Height)
                    Paused = $false
                }
                return $true
            }
        }

        # Fallback: WPF MediaElement (only loaded if WallShiftVideo.exe is unavailable)
        Initialize-AnimatedWallpaperInterop -IncludeWpf
        $win = New-Object System.Windows.Window
        $win.WindowStyle = [System.Windows.WindowStyle]::None
        $win.ResizeMode = [System.Windows.ResizeMode]::NoResize
        $win.ShowInTaskbar = $false
        $win.Background = [System.Windows.Media.Brushes]::Black
        $win.Left = $Left
        $win.Top = $Top
        $win.Width = $Width
        $win.Height = $Height

        $media = New-Object System.Windows.Controls.MediaElement
        $media.LoadedBehavior = [System.Windows.Controls.MediaState]::Manual
        $media.UnloadedBehavior = [System.Windows.Controls.MediaState]::Manual
        $media.Stretch = [System.Windows.Media.Stretch]::UniformToFill
        $media.Volume = 0
        $media.IsMuted = $true
        $media.Source = New-Object System.Uri($FilePath)
        $media.Add_MediaEnded({
            param($s, $e)
            $s.Position = [TimeSpan]::Zero
            $s.Play()
        })
        $win.Content = $media
        $win.Show()

        $hwnd = (New-Object System.Windows.Interop.WindowInteropHelper($win)).Handle
        [WallShiftAnimatedInterop]::AttachBehindIcons($hwnd, $Left, $Top, $Width, $Height)
        $media.Play()

        $script:AnimatedHosts[$MonitorId] = @{
            Type   = 'video'
            Path   = $FilePath
            Left   = $Left
            Top    = $Top
            Width  = $Width
            Height = $Height
            Right  = ($Left + $Width)
            Bottom = ($Top + $Height)
            Window = $win
            Media  = $media
            Paused = $false
        }
        return $true
    }
}

function Update-WallShiftAnimatedPlayback {
    param([bool]$PauseOnFullscreen = $true)
    if ($script:AnimatedHosts.Count -eq 0) { return }
    $hasNative = $false
    foreach ($entry in @($script:AnimatedHosts.Values)) {
        if ($entry.Type -eq 'native-video') {
            $hasNative = $true
            continue
        }
        if ($entry.Type -ne 'video' -or $null -eq $entry.Media) { continue }
        $shouldPause = $PauseOnFullscreen -and [WallShiftAnimatedInterop]::IsForegroundFullscreenOnRect(
            [int]$entry.Left, [int]$entry.Top, [int]$entry.Right, [int]$entry.Bottom
        )
        try {
            if ($shouldPause -and -not $entry.Paused) {
                $entry.Media.Pause()
                $entry.Paused = $true
            }
            elseif (-not $shouldPause -and $entry.Paused) {
                $entry.Media.Play()
                $entry.Paused = $false
            }
        } catch {}
    }
    if ($hasNative -and $script:NativeVideoPauseFs -ne $PauseOnFullscreen) {
        $flag = if ($PauseOnFullscreen) { '1' } else { '0' }
        if (Send-NativeVideoCommand -CommandLine "PAUSEFS|$flag") {
            $script:NativeVideoPauseFs = $PauseOnFullscreen
        }
    }
}
