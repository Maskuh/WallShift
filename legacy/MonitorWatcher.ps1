# ============================================================
# MonitorWatcher.ps1
# Unified WallShift monitor/network watcher & wallpaper engine
#
# Usage:
#   Watcher (background): & .\MonitorWatcher.ps1
#   Apply once (manual):  & .\MonitorWatcher.ps1 -ApplyOnce
# ============================================================

[CmdletBinding()]
param(
    [switch]$ApplyOnce,
    [switch]$ForceApply,
    [string]$Reason = 'Manual',
    [switch]$OpenSettings
)

$ErrorActionPreference = 'Stop'

$ScriptDir = if (-not [string]::IsNullOrWhiteSpace($PSScriptRoot)) {
    $PSScriptRoot
} else {
    Split-Path -Parent $MyInvocation.MyCommand.Path
}

$ConfigPath = Join-Path $ScriptDir 'wallshift-config.json'
$LogFile = Join-Path $ScriptDir 'WallShift.log'
try {
    $probe = Join-Path $ScriptDir ('.dh_write_probe_' + [guid]::NewGuid().ToString('N'))
    [System.IO.File]::WriteAllText($probe, 'x')
    Remove-Item -LiteralPath $probe -Force -ErrorAction SilentlyContinue
} catch {
    $fallbackLogDir = Join-Path $env:LOCALAPPDATA 'WallShift'
    if (-not (Test-Path -LiteralPath $fallbackLogDir)) { New-Item -ItemType Directory -Force -Path $fallbackLogDir | Out-Null }
    $LogFile = Join-Path $fallbackLogDir 'WallShift.log'
}
$IconPath   = if (Test-Path (Join-Path $ScriptDir 'Photos\WallShift.ico')) { Join-Path $ScriptDir 'Photos\WallShift.ico' } else { Join-Path $ScriptDir 'assets\WallShift.ico' }
$script:DefaultLogMaxBytes = 1048576
$SettingsUiPath = Join-Path $ScriptDir 'SettingsUI.ps1'
if (Test-Path -LiteralPath $SettingsUiPath) { . $SettingsUiPath }
$AnimatedWallpaperPath = Join-Path $ScriptDir 'AnimatedWallpaper.ps1'
if (Test-Path -LiteralPath $AnimatedWallpaperPath) { . $AnimatedWallpaperPath }

function Get-DefaultWindowsFallbackWallpaper {
    $preferred = 'C:\Windows\Web\Wallpaper\Windows\img19.jpg'
    if (Test-Path -LiteralPath $preferred) { return $preferred }
    if (Test-Path -LiteralPath 'C:\Windows\Web\Wallpaper') {
        $first = Get-ChildItem -LiteralPath 'C:\Windows\Web\Wallpaper' -Recurse -File -ErrorAction SilentlyContinue |
            Where-Object { $_.Extension -in @('.jpg','.jpeg','.png','.bmp') } |
            Sort-Object FullName | Select-Object -First 1 -ExpandProperty FullName
        if ($first) { return $first }
    }
    return $preferred
}

function Get-AnimatedBackdropPath {
    param([string]$FallbackStatic = '')
    $candidates = @(
        (Join-Path $ScriptDir 'assets\animated-placeholder.png'),
        (Join-Path $ScriptDir 'Photos\animated-placeholder.png')
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c) { return $c }
    }
    if (-not [string]::IsNullOrWhiteSpace($FallbackStatic) -and (Test-Path -LiteralPath $FallbackStatic)) {
        return $FallbackStatic
    }
    return (Get-DefaultWindowsFallbackWallpaper)
}

# ------------------------------------------------------------
# Logging with automatic rotation
# ------------------------------------------------------------

function Invoke-WallShiftLogRotation {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [int]$MaxBytes = 1048576
    )

    if ($MaxBytes -le 0) { return }
    try {
        if (Test-Path -LiteralPath $Path) {
            $info = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
            if ($null -ne $info -and $info.Length -ge $MaxBytes) {
                Move-Item -LiteralPath $Path -Destination "$Path.old" -Force
            }
        }
    } catch {}
}

function Write-WallShiftLog {
    param(
        [Parameter(Mandatory = $true)][string]$Message,
        [string]$Path = $LogFile,
        [int]$MaxBytes = $script:DefaultLogMaxBytes,
        [switch]$PassThruConsole
    )

    $entry = "[$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff')] $Message"
    try {
        Invoke-WallShiftLogRotation -Path $Path -MaxBytes $MaxBytes
        [System.IO.File]::AppendAllText($Path, $entry + [Environment]::NewLine, [System.Text.Encoding]::UTF8)
    } catch {}

    if ($PassThruConsole) {
        Write-Host $entry
    }
}

# ------------------------------------------------------------
# Unified config helpers (wallshift-config.json -> Wallpaper)
# ------------------------------------------------------------

function Resolve-WallShiftAssetPath {
    param(
        [Parameter(Mandatory = $true)][string]$Root,
        [AllowEmptyString()][string]$PathValue
    )

    if ([string]::IsNullOrWhiteSpace($PathValue)) { return '' }
    $expanded = [Environment]::ExpandEnvironmentVariables($PathValue.Trim())
    if ([System.IO.Path]::IsPathRooted($expanded)) { return $expanded }
    return (Join-Path $Root $expanded)
}

function Get-DefaultWallpaperSettings {
    return [ordered]@{
        AutoFallbackOnUntrustedNetwork = $true
        ForceFallbackWallpaper = $false
        PauseAutoSwitching     = $false
        PauseAnimatedOnFullscreen = $true
        FallbackWallpaper      = (Get-DefaultWindowsFallbackWallpaper)
        MainWallpaper          = 'Photos\main.png'
        SecondaryWallpaper     = 'Photos\secondary.png'
        PreferredPrimaryId     = ''
        KnownSecondaryIds      = @()
        TvMonitorRules         = @()
        ResolutionRules        = @(
            [ordered]@{ Width = 1024; Height = 600; Wallpaper = 'Photos\tablet_landscape.png'; Label = '1024x600 (landscape)' },
            [ordered]@{ Width = 600; Height = 1024; Wallpaper = 'Photos\tablet_portrait.png'; Label = '600x1024 (portrait)' }
        )
        MainWallpaperPresets   = @()
        DebounceMs             = 150
        ShowTrayIcon           = $true
        LogMaxBytes            = 1048576
    }
}

function Get-WallpaperSettings {
    $defaults = Get-DefaultWallpaperSettings
    if (-not (Test-Path -LiteralPath $ConfigPath)) {
        return [PSCustomObject]$defaults
    }

    try {
        $raw = Get-Content -LiteralPath $ConfigPath -Raw -Encoding UTF8 | ConvertFrom-Json
        $section = if ($null -ne $raw -and $null -ne $raw.PSObject.Properties['Wallpaper'] -and $null -ne $raw.Wallpaper) {
            $raw.Wallpaper
        } else {
            $null
        }

        $merged = [ordered]@{}
        foreach ($key in $defaults.Keys) {
            $prop = if ($null -ne $section) { $section.PSObject.Properties[$key] } else { $null }
            $merged[$key] = if ($null -ne $prop -and $null -ne $prop.Value) { $prop.Value } else { $defaults[$key] }
        }
        if ($null -ne $section) {
            foreach ($prop in $section.PSObject.Properties) {
                if (-not $merged.Contains($prop.Name)) {
                    $merged[$prop.Name] = $prop.Value
                }
            }
        }
        return [PSCustomObject]$merged
    }
    catch {
        Write-WallShiftLog -Message "WARNING: Invalid wallshift-config.json ($($_.Exception.Message)); using defaults."
        return [PSCustomObject]$defaults
    }
}

function Save-WallpaperSettings {
    param([Parameter(Mandatory = $true)]$WallpaperSettings)

    $fullConfig = [ordered]@{}
    if (Test-Path -LiteralPath $ConfigPath) {
        try {
            $existing = Get-Content -LiteralPath $ConfigPath -Raw -Encoding UTF8 | ConvertFrom-Json
            if ($null -ne $existing) {
                foreach ($p in $existing.PSObject.Properties) {
                    $fullConfig[$p.Name] = $p.Value
                }
            }
        } catch {}
    }

    # Ensure single-item collections always serialize as JSON arrays [...] instead of flattening in PS 5.1
    $normWp = [ordered]@{}
    foreach ($p in $WallpaperSettings.PSObject.Properties) {
        if ($p.Name -in @('KnownSecondaryIds', 'TvMonitorRules', 'ResolutionRules', 'MainWallpaperPresets')) {
            $normWp[$p.Name] = @($p.Value)
        } else {
            $normWp[$p.Name] = $p.Value
        }
    }
    $fullConfig['Wallpaper'] = $normWp
    $tempPath = "$ConfigPath.tmp"
    $json = $fullConfig | ConvertTo-Json -Depth 8
    # Patch PS 5.1 single-item array flattening if ConvertTo-Json collapsed any list key to {...}
    foreach ($arrKey in @('KnownSecondaryIds', 'TvMonitorRules', 'ResolutionRules', 'MainWallpaperPresets')) {
        $json = [System.Text.RegularExpressions.Regex]::Replace(
            $json,
            '("' + $arrKey + '"\s*:\s*)(\{[^{}]*\})',
            '$1[$2]'
        )
    }
    [System.IO.File]::WriteAllText($tempPath, $json + [Environment]::NewLine, (New-Object System.Text.UTF8Encoding($false)))
    Move-Item -LiteralPath $tempPath -Destination $ConfigPath -Force
}

function Get-MonitorIdentifyList {
    param($Desktop)
    $list = @()
    try {
        $mons = @($Desktop.GetMonitors())
        $imap = Get-MonitorIdMap -Monitors $mons
        $live = [WallpaperInterop.DesktopWallpaper]::GetLiveDisplayState()
        $pb = $live.PrimaryBounds
        foreach ($m in $mons) {
            $sid = $imap[$m.DevicePath]
            $w = if ($m.HasBounds) { $m.Bounds.Right - $m.Bounds.Left } else { 0 }
            $h = if ($m.HasBounds) { $m.Bounds.Bottom - $m.Bounds.Top } else { 0 }
            $isPrim = ($m.HasBounds -and $m.Bounds.Left -eq $pb.Left -and $m.Bounds.Top -eq $pb.Top -and $m.Bounds.Right -eq $pb.Right -and $m.Bounds.Bottom -eq $pb.Bottom)
            $label = if ($w -gt 0 -and $h -gt 0) {
                $p = if ($isPrim) { ', Primary' } else { '' }
                "$sid (${w}x${h}${p})"
            } else { $sid }
            $list += [PSCustomObject]@{
                ShortId   = $sid
                Label     = $label
                HasBounds = [bool]$m.HasBounds
                Left      = if ($m.HasBounds) { [int]$m.Bounds.Left } else { 0 }
                Top       = if ($m.HasBounds) { [int]$m.Bounds.Top } else { 0 }
                Width     = [int]$w
                Height    = [int]$h
                IsPrimary = [bool]$isPrim
            }
        }
    } catch {}
    return ,$list
}

function Get-MonitorBaseId {
    param([string]$DevicePath)

    if ($DevicePath -match 'DISPLAY#([^#]+)#') { return $Matches[1] }
    if ($DevicePath -match 'DISPLAY\\([^\\]+)\\') { return $Matches[1] }
    return 'Unknown'
}

function Get-MonitorUid {
    param([string]$DevicePath)

    if ($DevicePath -match '(UID\d+)') { return $Matches[1] }
    return ''
}

function Get-MonitorShortId {
    param([string]$DevicePath, [switch]$ForceUid)

    $base = Get-MonitorBaseId $DevicePath
    $uid  = Get-MonitorUid $DevicePath
    if ($uid -and ($ForceUid -or $base -eq 'Default_Monitor')) {
        return "${base}_${uid}"
    }
    return $base
}

function Get-MonitorIdMap {
    param($Monitors)

    $counts = @{}
    foreach ($m in @($Monitors)) {
        $b = Get-MonitorBaseId $m.DevicePath
        $counts[$b] = ([int]$counts[$b]) + 1
    }
    $map = @{}
    foreach ($m in @($Monitors)) {
        $b = Get-MonitorBaseId $m.DevicePath
        $dup = ($counts[$b] -gt 1)
        $map[$m.DevicePath] = Get-MonitorShortId -DevicePath $m.DevicePath -ForceUid:$dup
    }
    return $map
}

# ------------------------------------------------------------
# Desktop Wallpaper COM Interop (compiled once)
# ------------------------------------------------------------

function Initialize-WallpaperInterop {
    Add-Type -AssemblyName System.Windows.Forms

    if ('WallpaperInterop.IDesktopWallpaper' -as [type]) { return }

    $interopSource = @"
using System;
using System.Runtime.InteropServices;

namespace WallpaperInterop
{
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [ComImport]
    [Guid("B92B56A9-8B55-4E14-9A89-0199BBB6F93B")]
    [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IDesktopWallpaper
    {
        void SetWallpaper([MarshalAs(UnmanagedType.LPWStr)] string monitorID, [MarshalAs(UnmanagedType.LPWStr)] string wallpaper);
        [return: MarshalAs(UnmanagedType.LPWStr)]
        string GetWallpaper([MarshalAs(UnmanagedType.LPWStr)] string monitorID);
        [return: MarshalAs(UnmanagedType.LPWStr)]
        string GetMonitorDevicePathAt(uint monitorIndex);
        uint GetMonitorDevicePathCount();
        RECT GetMonitorRECT([MarshalAs(UnmanagedType.LPWStr)] string monitorID);
    }

    [ComImport]
    [Guid("C2CF3110-460E-4FC1-B9D0-8A1C0C9CC4BD")]
    public class DesktopWallpaperCoclass { }

    public class MonitorInfo
    {
        public string DevicePath;
        public RECT Bounds;
        public bool HasBounds;
    }

    public class LiveDisplayState
    {
        public int ScreenCount;
        public bool HasPrimary;
        public RECT PrimaryBounds;
    }

    public class DesktopWallpaper
    {
        private const uint MONITORINFOF_PRIMARY = 1;

        [StructLayout(LayoutKind.Sequential)]
        private struct MONITORINFO
        {
            public int cbSize;
            public RECT rcMonitor;
            public RECT rcWork;
            public uint dwFlags;
        }

        private delegate bool MonitorEnumProc(IntPtr hMonitor, IntPtr hdcMonitor, ref RECT lprcMonitor, IntPtr dwData);

        [DllImport("user32.dll")]
        private static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr lprcClip, MonitorEnumProc lpfnEnum, IntPtr dwData);

        [DllImport("user32.dll")]
        private static extern bool GetMonitorInfo(IntPtr hMonitor, ref MONITORINFO lpmi);

        private IDesktopWallpaper dw;

        public void Dispose()
        {
            if (dw != null)
            {
                try { Marshal.ReleaseComObject(dw); } catch { }
                dw = null;
            }
        }

        public static DesktopWallpaper Create()
        {
            var result = new DesktopWallpaper();
            result.dw = (IDesktopWallpaper)(new DesktopWallpaperCoclass());
            return result;
        }

        public static LiveDisplayState GetLiveDisplayState()
        {
            var state = new LiveDisplayState();
            MonitorEnumProc callback = (IntPtr hMon, IntPtr hdc, ref RECT rc, IntPtr data) =>
            {
                var mi = new MONITORINFO { cbSize = Marshal.SizeOf(typeof(MONITORINFO)) };
                if (GetMonitorInfo(hMon, ref mi))
                {
                    state.ScreenCount++;
                    if ((mi.dwFlags & MONITORINFOF_PRIMARY) != 0)
                    {
                        state.HasPrimary = true;
                        state.PrimaryBounds = mi.rcMonitor;
                    }
                }
                return true;
            };
            EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, callback, IntPtr.Zero);
            return state;
        }

        public void Reconnect()
        {
            Dispose();
            dw = (IDesktopWallpaper)(new DesktopWallpaperCoclass());
        }

        public MonitorInfo[] GetMonitors()
        {
            uint count;
            try { count = dw.GetMonitorDevicePathCount(); }
            catch { Reconnect(); count = dw.GetMonitorDevicePathCount(); }

            MonitorInfo[] monitors = new MonitorInfo[count];
            for (uint i = 0; i < count; i++)
            {
                string id = dw.GetMonitorDevicePathAt(i);
                var monitor = new MonitorInfo { DevicePath = id, HasBounds = false };
                try { monitor.Bounds = dw.GetMonitorRECT(id); monitor.HasBounds = true; }
                catch { monitor.HasBounds = false; }
                monitors[i] = monitor;
            }
            return monitors;
        }

        public void SetWallpaper(string monitorID, string wallpaper) { dw.SetWallpaper(monitorID, wallpaper); }
        public void SetAllWallpapers(string wallpaper) { dw.SetWallpaper(null, wallpaper); }
    }
}
"@

    Add-Type -TypeDefinition $interopSource -Language CSharp
}

# ------------------------------------------------------------
# Network Trust Check (physical adapters only)
# ------------------------------------------------------------

function Get-WallShiftNetworkState {
    $physicalAdapters = @(
        Get-NetAdapter -Physical -ErrorAction SilentlyContinue |
            Where-Object { $_.Status -eq 'Up' }
    )

    if ($physicalAdapters.Count -eq 0) {
        return @{
            UseFallback = $true
            Reason      = 'No connected physical network adapters'
            Summary     = 'Offline (no physical adapter)'
            CheckedAt   = (Get-Date)
        }
    }

    $profiles = @(Get-NetConnectionProfile -ErrorAction SilentlyContinue)
    $useFallback = $false
    $reasons = New-Object System.Collections.Generic.List[string]
    $details = New-Object System.Collections.Generic.List[string]

    foreach ($adapter in $physicalAdapters) {
        $matching = @($profiles | Where-Object { $_.InterfaceIndex -eq $adapter.InterfaceIndex })
        if ($matching.Count -eq 0) {
            $useFallback = $true
            $reasons.Add("No profile for $($adapter.Name)")
            $details.Add("$($adapter.Name)=NoProfile")
            continue
        }

        foreach ($profile in $matching) {
            $cat = [string]$profile.NetworkCategory
            $details.Add("$($adapter.Name):$($profile.Name)=$cat")
            if ($cat -ne 'Private') {
                $useFallback = $true
                $reasons.Add("Non-Private network '$($profile.Name)' ($cat)")
            }
        }
    }

    return @{
        UseFallback = $useFallback
        Reason      = if ($useFallback) { ($reasons -join '; ') } else { 'All physical networks Private' }
        Summary     = ($details -join ', ')
        CheckedAt   = (Get-Date)
    }
}

# ------------------------------------------------------------
# Wallpaper Engine
# ------------------------------------------------------------

function Update-WallShiftWallpapers {
    param(
        $Config = $null,
        [hashtable]$CachedNetworkState = $null,
        [switch]$RefreshNetwork,
        [switch]$ForceApply,
        [hashtable]$PreviousState = $null,
        [string]$Reason = 'Manual',
        $Desktop = $null,
        [switch]$PassThruConsole
    )

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $ownsDesktop = $false
    if ($null -eq $Config) { $Config = Get-WallpaperSettings }

    $maxBytes = if ($Config.LogMaxBytes -and [int]$Config.LogMaxBytes -gt 0) { [int]$Config.LogMaxBytes } else { $script:DefaultLogMaxBytes }
    if (-not $ForceApply -and [bool]$Config.PauseAutoSwitching) {
        $sw.Stop()
        return [PSCustomObject]@{ Applied = $false; SkippedUnchanged = $true; UseFallback = $false; HadUnboundedMonitor = $false; ElapsedMs = [int]$sw.ElapsedMilliseconds; NetworkState = $CachedNetworkState; State = $PreviousState; Summary = 'Paused' }
    }
    $forceFallback = [bool]$Config.ForceFallbackWallpaper
    $fallbackPath  = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$Config.FallbackWallpaper)
    $mainPath      = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$Config.MainWallpaper)
    $secondaryRaw  = [string]$Config.SecondaryWallpaper
    $secondaryPath = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue $secondaryRaw

    $tvRules = @()
    foreach ($rule in @($Config.TvMonitorRules)) {
        if ($null -ne $rule -and -not [string]::IsNullOrWhiteSpace([string]$rule.ShortId)) {
            $tvRules += @{
                ShortId   = [string]$rule.ShortId
                Wallpaper = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$rule.Wallpaper)
            }
        }
    }

    $preferredPrimaryId = if ($Config.PreferredPrimaryId) { [string]$Config.PreferredPrimaryId } else { '' }
    $knownSecondaryIds = @($Config.KnownSecondaryIds | ForEach-Object { [string]$_ })

    $resRules = @()
    foreach ($rule in @($Config.ResolutionRules)) {
        if ($null -ne $rule) {
            $resRules += @{
                Width     = [int]$rule.Width
                Height    = [int]$rule.Height
                Wallpaper = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$rule.Wallpaper)
            }
        }
    }

    try {
        if ([string]::IsNullOrWhiteSpace($fallbackPath) -or -not (Test-Path -LiteralPath $fallbackPath)) {
            $fallbackPath = Get-DefaultWindowsFallbackWallpaper
        }
        $hasAnimHelper = [bool](Get-Command Test-IsAnimatedWallpaper -ErrorAction SilentlyContinue)
        $fallbackStaticPath = if ($hasAnimHelper -and (Test-IsAnimatedWallpaper $fallbackPath)) {
            Get-DefaultWindowsFallbackWallpaper
        } else {
            $fallbackPath
        }
        $animatedBackdropPath = Get-AnimatedBackdropPath -FallbackStatic $fallbackStaticPath
        if ([string]::IsNullOrWhiteSpace($mainPath) -or -not (Test-Path -LiteralPath $mainPath)) { $mainPath = $fallbackPath }
        $hasSecondaryWallpaper = (-not [string]::IsNullOrWhiteSpace($secondaryRaw) -and -not [string]::IsNullOrWhiteSpace($secondaryPath) -and (Test-Path -LiteralPath $secondaryPath))
        if (-not $hasSecondaryWallpaper) { $secondaryPath = $fallbackPath }
        foreach ($r in $tvRules) { if (-not $r.Wallpaper -or -not (Test-Path -LiteralPath $r.Wallpaper)) { $r.Wallpaper = $fallbackPath } }
        foreach ($r in $resRules) { if (-not $r.Wallpaper -or -not (Test-Path -LiteralPath $r.Wallpaper)) { $r.Wallpaper = $fallbackPath } }

        $networkState = $CachedNetworkState
        $useFallback = $forceFallback
        $fallbackReason = ''

        if ($forceFallback) {
            $fallbackReason = 'Manual override'
        }
        elseif ([bool]$Config.AutoFallbackOnUntrustedNetwork) {
            if ($RefreshNetwork -or $null -eq $networkState) {
                $networkState = Get-WallShiftNetworkState
            }
            $useFallback = [bool]$networkState.UseFallback
            $fallbackReason = [string]$networkState.Reason
        }
        else {
            $useFallback = $false
            $fallbackReason = ''
        }

        Initialize-WallpaperInterop
        if ($null -eq $Desktop) {
            $Desktop = [WallpaperInterop.DesktopWallpaper]::Create()
            $ownsDesktop = $true
        }

        $monitors = @($Desktop.GetMonitors())
        $idMap = Get-MonitorIdMap -Monitors $monitors
        $activeMonitors = @($monitors | Where-Object {
            $_.HasBounds -and $_.Bounds.Right -gt $_.Bounds.Left -and $_.Bounds.Bottom -gt $_.Bounds.Top
        })

        # Query Win32 directly instead of WinForms Screen.AllScreens/PrimaryScreen
        # because WinForms can cache stale bounds across rapid display transitions.
        $liveDisplay = [WallpaperInterop.DesktopWallpaper]::GetLiveDisplayState()
        if (-not $liveDisplay.HasPrimary -or $liveDisplay.ScreenCount -eq 0) {
            throw 'Windows did not identify a primary display.'
        }
        $primaryBounds = $liveDisplay.PrimaryBounds

        if ($activeMonitors.Count -gt 1 -and $liveDisplay.ScreenCount -eq 1 -and -not $useFallback) {
            $useFallback = $true
            $fallbackReason = 'Duplicate/Mirror mode'
        }

        # Check whether PreferredPrimaryId is actively connected (and not a resolution-rule device).
        $preferredIsActive = $false
        if (-not [string]::IsNullOrWhiteSpace($preferredPrimaryId)) {
            foreach ($m in $activeMonitors) {
                $mShort = Get-MonitorShortId $m.DevicePath
                if ($mShort -eq $preferredPrimaryId) {
                    $mw = $m.Bounds.Right - $m.Bounds.Left
                    $mh = $m.Bounds.Bottom - $m.Bounds.Top
                    $isResDevice = $false
                    foreach ($rule in $resRules) {
                        if ($mw -eq $rule.Width -and $mh -eq $rule.Height) {
                            $isResDevice = $true
                            break
                        }
                    }
                    if (-not $isResDevice) {
                        $preferredIsActive = $true
                        break
                    }
                }
            }
        }

        $assignments = @{}
        $skipped = New-Object System.Collections.Generic.List[string]
        $planLines = New-Object System.Collections.Generic.List[string]
        $hadUnboundedMonitor = $false

        if ($useFallback) {
            $planLines.Add("ALL=$(Split-Path -Leaf $fallbackPath)")
        }
        else {
            foreach ($monitor in $monitors) {
                $id = $monitor.DevicePath
                $shortId = $idMap[$id]
                $baseId  = Get-MonitorBaseId $id
                $wallpaper = $null

                if (-not $monitor.HasBounds) {
                    $hadUnboundedMonitor = $true
                    $skipped.Add($shortId)
                    continue
                }

                # Specific per-monitor rules (ShortId / unique UID) take priority over generic resolution rules.
                foreach ($rule in $tvRules) {
                    if ($shortId -eq $rule.ShortId) {
                        $wallpaper = $rule.Wallpaper
                        break
                    }
                }
                if ($null -eq $wallpaper -and $baseId -ne $shortId) {
                    foreach ($rule in $tvRules) {
                        if ($baseId -eq $rule.ShortId) {
                            $wallpaper = $rule.Wallpaper
                            break
                        }
                    }
                }

                if ($null -eq $wallpaper -and $monitor.HasBounds) {
                    $w = $monitor.Bounds.Right - $monitor.Bounds.Left
                    $h = $monitor.Bounds.Bottom - $monitor.Bounds.Top
                    foreach ($rule in $resRules) {
                        if ($w -eq $rule.Width -and $h -eq $rule.Height) {
                            $wallpaper = $rule.Wallpaper
                            break
                        }
                    }
                }

                if ($null -eq $wallpaper -and $monitor.HasBounds) {
                    $isPrimary = (
                        $monitor.Bounds.Left -eq $primaryBounds.Left -and
                        $monitor.Bounds.Top -eq $primaryBounds.Top -and
                        $monitor.Bounds.Right -eq $primaryBounds.Right -and
                        $monitor.Bounds.Bottom -eq $primaryBounds.Bottom
                    )
                    if ($preferredIsActive) {
                        if ($shortId -eq $preferredPrimaryId) {
                            $wallpaper = $mainPath
                        }
                        elseif ($hasSecondaryWallpaper -or ($shortId -in $knownSecondaryIds)) {
                            $wallpaper = $secondaryPath
                        }
                        else {
                            $wallpaper = $fallbackPath
                        }
                    }
                    elseif ($isPrimary) {
                        $wallpaper = $mainPath
                    }
                    elseif ($hasSecondaryWallpaper -or ($shortId -in $knownSecondaryIds)) {
                        $wallpaper = $secondaryPath
                    }
                    else {
                        $wallpaper = $fallbackPath
                    }
                }
                elseif ($null -eq $wallpaper -and ($shortId -in $knownSecondaryIds)) {
                    # Do not flash PreferredPrimaryId to SecondaryWallpaper while bounds are temporarily unavailable.
                    if ($preferredPrimaryId -and $shortId -eq $preferredPrimaryId) {
                        $hadUnboundedMonitor = $true
                        $skipped.Add($shortId)
                        continue
                    }
                    $wallpaper = $secondaryPath
                }
                elseif ($null -eq $wallpaper) {
                    $hadUnboundedMonitor = $true
                    $skipped.Add($shortId)
                    continue
                }

                $assignments[$id] = $wallpaper
                $planLines.Add("$shortId=$(Split-Path -Leaf $wallpaper)")
            }
        }

        $sortedSkipped = ($skipped | Sort-Object) -join ','
        $sigParts = if ($useFallback) {
            "FALLBACK|$fallbackPath|$fallbackReason"
        } else {
            $sortedPairs = $assignments.Keys | Sort-Object | ForEach-Object { "$_=$($assignments[$_])" }
            "NORMAL|$($sortedPairs -join ';')|SKIP:$sortedSkipped"
        }

        if (-not $ForceApply -and $null -ne $PreviousState -and $PreviousState.Signature -eq $sigParts) {
            $sw.Stop()
            return [PSCustomObject]@{
                Applied             = $false
                SkippedUnchanged    = $true
                UseFallback         = $useFallback
                HadUnboundedMonitor = $hadUnboundedMonitor
                ElapsedMs           = [int]$sw.ElapsedMilliseconds
                NetworkState        = $networkState
                State               = $PreviousState
                Summary             = ($planLines -join ', ')
            }
        }

        $appliedAssignments = @{}
        $allSucceeded = $true
        $changeNotes = New-Object System.Collections.Generic.List[string]

        if ($useFallback) {
            if (Get-Command Stop-AllWallShiftAnimatedHosts -ErrorAction SilentlyContinue) {
                Stop-AllWallShiftAnimatedHosts
            }
            $Desktop.SetAllWallpapers($fallbackStaticPath)
            $changeNotes.Add("ALL -> $(Split-Path -Leaf $fallbackStaticPath) ($fallbackReason)")
        }
        else {
            # Stop animated hosts for any monitors that are no longer assigned
            if (Get-Command Stop-WallShiftAnimatedHost -ErrorAction SilentlyContinue -and $null -ne $script:AnimatedHosts) {
                foreach ($existingId in @($script:AnimatedHosts.Keys)) {
                    if (-not $assignments.ContainsKey($existingId)) {
                        Stop-WallShiftAnimatedHost -MonitorId $existingId
                    }
                }
            }

            $wasFallback = ($null -eq $PreviousState -or [bool]$PreviousState.UseFallback)
            foreach ($monitor in $monitors) {
                $id = $monitor.DevicePath
                if (-not $assignments.ContainsKey($id)) { continue }

                $target = $assignments[$id]
                $shortId = Get-MonitorShortId $id
                $isAnim = $hasAnimHelper -and (Test-IsAnimatedWallpaper $target)
                $alreadySet = (
                    -not $ForceApply -and
                    -not $wasFallback -and
                    $null -ne $PreviousState.Assignments -and
                    $PreviousState.Assignments.ContainsKey($id) -and
                    $PreviousState.Assignments[$id] -eq $target
                )
                if ($alreadySet) {
                    $appliedAssignments[$id] = $target
                    continue
                }

                try {
                    if ($isAnim) {
                        if ($ApplyOnce) {
                            $Desktop.SetWallpaper($id, $animatedBackdropPath)
                            $appliedAssignments[$id] = $target
                            $changeNotes.Add("$shortId -> $(Split-Path -Leaf $target) (animated; requires watcher)")
                        }
                        elseif ($monitor.HasBounds) {
                            $b = $monitor.Bounds
                            $mw = $b.Right - $b.Left
                            $mh = $b.Bottom - $b.Top
                            if (-not ($null -ne $script:AnimatedHosts -and $script:AnimatedHosts.ContainsKey($id))) {
                                try { $Desktop.SetWallpaper($id, $animatedBackdropPath) } catch {}
                            }
                            $ok = Set-WallShiftAnimatedWallpaper -MonitorId $id -FilePath $target -Left $b.Left -Top $b.Top -Width $mw -Height $mh
                            if ($ok) {
                                $appliedAssignments[$id] = $target
                                $changeNotes.Add("$shortId -> $(Split-Path -Leaf $target) (animated)")
                            } else {
                                $allSucceeded = $false
                                Write-WallShiftLog -Message "ERROR starting animated wallpaper for $shortId : $target" -MaxBytes $maxBytes -PassThruConsole:$PassThruConsole
                            }
                        }
                        else {
                            $hadUnboundedMonitor = $true
                            $skipped.Add($shortId)
                        }
                    }
                    else {
                        if (Get-Command Stop-WallShiftAnimatedHost -ErrorAction SilentlyContinue) {
                            Stop-WallShiftAnimatedHost -MonitorId $id
                        }
                        $Desktop.SetWallpaper($id, $target)
                        $appliedAssignments[$id] = $target
                        $changeNotes.Add("$shortId -> $(Split-Path -Leaf $target)")
                    }
                }
                catch {
                    $allSucceeded = $false
                    Write-WallShiftLog -Message "ERROR setting wallpaper for $shortId : $($_.Exception.Message)" -MaxBytes $maxBytes -PassThruConsole:$PassThruConsole
                }
            }

            if ($skipped.Count -gt 0) {
                $changeNotes.Add("skipped: $($skipped -join ', ')")
            }
        }

        $sw.Stop()
        $modeLabel = if ($useFallback) { 'Fallback' } else { 'Normal' }
        $netLabel = if ($forceFallback) { 'override' } elseif ($null -ne $networkState) { $networkState.Summary } else { 'unknown' }
        $detailText = if ($changeNotes.Count -gt 0) { $changeNotes -join ' | ' } else { $planLines -join ', ' }
        Write-WallShiftLog -Message "$Reason | $modeLabel | $detailText | net: $netLabel | $($sw.ElapsedMilliseconds) ms" -MaxBytes $maxBytes -PassThruConsole:$PassThruConsole

        $newState = @{
            Signature   = if ($allSucceeded) { $sigParts } else { '' }
            UseFallback = $useFallback
            Assignments = $appliedAssignments
        }

        return [PSCustomObject]@{
            Applied             = $true
            SkippedUnchanged    = $false
            UseFallback         = $useFallback
            HadUnboundedMonitor = $hadUnboundedMonitor
            ElapsedMs           = [int]$sw.ElapsedMilliseconds
            NetworkState        = $networkState
            State               = $newState
            Summary             = ($planLines -join ', ')
        }
    }
    catch {
        $sw.Stop()
        Write-WallShiftLog -Message "ERROR ($Reason): $($_.Exception.Message)" -MaxBytes $maxBytes -PassThruConsole:$PassThruConsole
        return [PSCustomObject]@{
            Applied             = $false
            SkippedUnchanged    = $false
            UseFallback         = $false
            HadUnboundedMonitor = $false
            ElapsedMs           = [int]$sw.ElapsedMilliseconds
            NetworkState        = $CachedNetworkState
            State               = $PreviousState
            Summary             = "ERROR: $($_.Exception.Message)"
        }
    }
    finally {
        if ($ownsDesktop -and $null -ne $Desktop) { $Desktop.Dispose() }
    }
}

# ------------------------------------------------------------
# One-shot CLI mode (-ApplyOnce)
# ------------------------------------------------------------

if ($OpenSettings) {
    $cfgNow = Get-WallpaperSettings
    Initialize-WallpaperInterop
    $monInfos = @()
    try {
        $dw = [WallpaperInterop.DesktopWallpaper]::Create()
        $monInfos = Get-MonitorIdentifyList -Desktop $dw
        $dw.Dispose()
    } catch {}
    $detected = @($monInfos | Where-Object { $_.HasBounds -and $_.ShortId -and $_.ShortId -ne 'Unknown' } | ForEach-Object { $_.Label })
    $updated = Show-WallShiftSettingsDialog -RootDir $ScriptDir -CurrentConfig $cfgNow -DetectedMonitors $detected -IconPath $IconPath -OnIdentify {
        Show-WallShiftIdentifyOverlay -MonitorInfos $monInfos
    }
    if ($null -ne $updated) {
        Save-WallpaperSettings -WallpaperSettings $updated
        [void](Update-WallShiftWallpapers -Config $updated -RefreshNetwork -ForceApply -Reason 'Settings UI saved')
    }
    exit 0
}

if ($ApplyOnce) {
    $res = Update-WallShiftWallpapers -RefreshNetwork -ForceApply:([bool]$ForceApply) -Reason $Reason -PassThruConsole
    if ($res.Summary -like 'ERROR:*') { exit 1 }
    exit 0
}

# ------------------------------------------------------------
# Background Watcher Form (WinForms STA + Tray + Notifications)
# ------------------------------------------------------------

$script:Config = Get-WallpaperSettings
$script:DebounceMs = if ($script:Config.DebounceMs -and [int]$script:Config.DebounceMs -ge 0) { [int]$script:Config.DebounceMs } else { 150 }
$script:LogMaxBytes = if ($script:Config.LogMaxBytes -and [int]$script:Config.LogMaxBytes -gt 0) { [int]$script:Config.LogMaxBytes } else { $script:DefaultLogMaxBytes }

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

$watcherSource = @'
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

public class WallShiftWatcherForm : Form
{
    private const int WM_DISPLAYCHANGE     = 0x007E;
    private const int WM_DEVICECHANGE      = 0x0219;
    private const int WM_POWERBROADCAST    = 0x0218;
    private const int PBT_APMRESUMEAUTO    = 0x0012;

    private const int DBT_DEVICEARRIVAL           = 0x8000;
    private const int DBT_DEVICEREMOVECOMPLETE    = 0x8004;
    private const int DBT_DEVTYP_DEVICEINTERFACE  = 5;
    private const int DEVICE_NOTIFY_WINDOW_HANDLE = 0x00000000;

    private static readonly Guid GUID_DEVINTERFACE_MONITOR   = new Guid("E6F07B5F-EE97-4A90-B076-33F57BF4EAA7");
    private static readonly Guid GUID_DISPLAY_DEVICE_ARRIVAL = new Guid("1CA05180-A699-450A-9A0C-DE4FBE3DDD89");
    private static readonly string MutexName = @"Local\WallShift_MonitorWatcher";

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DEV_BROADCAST_DEVICEINTERFACE
    {
        public int dbcc_size;
        public int dbcc_devicetype;
        public int dbcc_reserved;
        public Guid dbcc_classguid;
        public short dbcc_name;
    }

    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr RegisterDeviceNotification(IntPtr hRecipient, IntPtr NotificationFilter, int Flags);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool UnregisterDeviceNotification(IntPtr Handle);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int RegisterWindowMessage(string lpString);

    private const int WM_COMMAND = 0x0111;
    private static readonly IntPtr TOGGLE_DESKTOP_ICONS_CMD = new IntPtr(0x7402);

    private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string lpClassName, string lpWindowName);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindowEx(IntPtr hwndParent, IntPtr hwndChildAfter, string lpszClass, string lpszWindow);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern IntPtr SendMessage(IntPtr hWnd, int Msg, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr hWnd);

    [DllImport("kernel32.dll")]
    private static extern bool SetProcessWorkingSetSize(IntPtr hProcess, IntPtr minSize, IntPtr maxSize);

    public static void TrimWorkingSet()
    {
        try
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
            SetProcessWorkingSetSize(Process.GetCurrentProcess().Handle, new IntPtr(-1), new IntPtr(-1));
        }
        catch { }
    }

    private static IntPtr FindDesktopShellView()
    {
        IntPtr progman = FindWindow("Progman", null);
        if (progman != IntPtr.Zero)
        {
            IntPtr defView = FindWindowEx(progman, IntPtr.Zero, "SHELLDLL_DefView", null);
            if (defView != IntPtr.Zero) return defView;
        }

        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr topHandle, IntPtr lParam)
        {
            IntPtr p = FindWindowEx(topHandle, IntPtr.Zero, "SHELLDLL_DefView", null);
            if (p != IntPtr.Zero)
            {
                found = p;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static bool AreDesktopIconsVisible()
    {
        IntPtr defView = FindDesktopShellView();
        if (defView == IntPtr.Zero) return true;
        IntPtr listView = FindWindowEx(defView, IntPtr.Zero, "SysListView32", "FolderView");
        if (listView == IntPtr.Zero)
            listView = FindWindowEx(defView, IntPtr.Zero, "SysListView32", null);
        if (listView == IntPtr.Zero) return true;
        return IsWindowVisible(listView);
    }

    public static bool ToggleDesktopIcons()
    {
        IntPtr defView = FindDesktopShellView();
        if (defView == IntPtr.Zero) return false;
        SendMessage(defView, WM_COMMAND, TOGGLE_DESKTOP_ICONS_CMD, IntPtr.Zero);
        return true;
    }

    private readonly int wmTaskbarCreated;
    private readonly string logPath;
    private readonly int logMaxBytes;
    private readonly string configPath;
    private readonly string scriptDir;
    private readonly string iconPath;
    private readonly string tabletLauncherPath;
    private readonly int debounceMs;
    private readonly bool showTrayIcon;

    private readonly Mutex instanceMutex;
    private readonly bool ownsMutex;

    private System.Windows.Forms.Timer debounceTimer;
    private System.Windows.Forms.Timer settleTimer;
    private System.Windows.Forms.Timer animatedTimer;
    private int settleAttempts;
    private FileSystemWatcher configWatcher;
    private NotifyIcon trayIcon;
    private ToolStripMenuItem statusMenuItem;
    private ToolStripMenuItem monitorsMenuItem;
    private ToolStripMenuItem fallbackMenuItem;
    private ToolStripMenuItem pauseMenuItem;
    private ToolStripMenuItem hideIconsMenuItem;
    private ToolStripMenuItem mainWallpaperMenuItem;

    private IntPtr monitorNotifyHandle = IntPtr.Zero;
    private IntPtr displayNotifyHandle = IntPtr.Zero;

    private Process launcherProcess;
    private bool closing;
    private bool updating;

    private string pendingReason;
    private bool pendingRefreshNetwork;
    private bool pendingForceApply;
    private bool pendingReloadConfig;
    private DateTime lastConfigEventUtc = DateTime.MinValue;

    public bool OwnsMutex { get { return ownsMutex; } }
    public Action<string, bool, bool, bool> RefreshCallback;
    public Action<bool> ToggleFallbackCallback;
    public Action<bool> TogglePauseCallback;
    public Func<string[][]> GetPresetsCallback;
    public Func<bool> GetPauseStateCallback;
    public Action OpenSettingsCallback;
    public Func<string> GetMainWallpaperCallback;
    public Action<string> SetMainWallpaperCallback;
    public Action AnimatedTickCallback;
    public Action IdentifyMonitorsCallback;

    public WallShiftWatcherForm(
        string watchDir,
        string watchConfigPath,
        string watchLogPath,
        int watchLogMaxBytes,
        string watchIconPath,
        string launcherPath,
        int debounceMilliseconds,
        bool enableTrayIcon)
    {
        scriptDir = watchDir;
        configPath = watchConfigPath;
        logPath = watchLogPath;
        logMaxBytes = watchLogMaxBytes > 0 ? watchLogMaxBytes : 1048576;
        iconPath = watchIconPath;
        tabletLauncherPath = launcherPath;
        debounceMs = debounceMilliseconds >= 0 ? debounceMilliseconds : 150;
        showTrayIcon = enableTrayIcon;

        wmTaskbarCreated = RegisterWindowMessage("TaskbarCreated");

        instanceMutex = new Mutex(true, MutexName, out ownsMutex);
        if (!ownsMutex)
        {
            WriteLog("Another watcher instance is already running. Exiting.");
            return;
        }

        ShowInTaskbar = false;
        FormBorderStyle = FormBorderStyle.FixedToolWindow;
        WindowState = FormWindowState.Minimized;
        Opacity = 0;
        Text = "WallShift Monitor Watcher";

        debounceTimer = new System.Windows.Forms.Timer();
        debounceTimer.Interval = Math.Max(1, debounceMs);
        debounceTimer.Tick += OnDebounceTick;

        settleTimer = new System.Windows.Forms.Timer();
        settleTimer.Interval = 600;
        settleTimer.Tick += OnSettleTick;

        animatedTimer = new System.Windows.Forms.Timer();
        animatedTimer.Interval = 1500;
        animatedTimer.Tick += OnAnimatedTick;
        animatedTimer.Start();

        Microsoft.Win32.SystemEvents.DisplaySettingsChanged += OnDisplaySettingsChanged;
        NetworkChange.NetworkAddressChanged += OnNetworkAddressChanged;
        NetworkChange.NetworkAvailabilityChanged += OnNetworkAvailabilityChanged;

        SetupConfigWatcher();
        if (showTrayIcon) SetupTrayIcon();
    }

    public void Run() { Application.Run(this); }

    public void UpdateTrayState(bool isFallback, bool manualOverride, string summary)
    {
        if (trayIcon == null) return;
        string mode = manualOverride ? "Fallback (manual)" : (isFallback ? "Fallback (auto)" : "Normal");
        bool isError = !string.IsNullOrEmpty(summary) && summary.StartsWith("ERROR:", StringComparison.OrdinalIgnoreCase);

        string[] parts = string.IsNullOrWhiteSpace(summary)
            ? new string[0]
            : summary.Split(new[] { ", " }, StringSplitOptions.RemoveEmptyEntries);

        string tip = isError
            ? "WallShift - Error"
            : ("WallShift - " + mode + (isFallback || parts.Length == 0 ? "" : " (" + parts.Length + (parts.Length == 1 ? " monitor)" : " monitors)")));
        if (tip.Length > 63) tip = tip.Substring(0, 63);
        try { trayIcon.Text = tip; } catch { }

        if (statusMenuItem != null)
            statusMenuItem.Text = isError ? "Status: ERROR" : ("Status: " + mode);

        if (monitorsMenuItem != null)
        {
            monitorsMenuItem.DropDownItems.Clear();
            if (parts.Length == 0)
            {
                monitorsMenuItem.Text = "Monitors (0)";
                var emptyItem = new ToolStripMenuItem("No active monitors") { Enabled = false };
                monitorsMenuItem.DropDownItems.Add(emptyItem);
            }
            else if (isError)
            {
                monitorsMenuItem.Text = "Details";
                var errItem = new ToolStripMenuItem(summary) { Enabled = false };
                monitorsMenuItem.DropDownItems.Add(errItem);
            }
            else
            {
                monitorsMenuItem.Text = isFallback
                    ? "Fallback details"
                    : ("Monitors (" + parts.Length + ")");
                foreach (string line in parts)
                {
                    string entryText = line.Trim();
                    string shortIdCopy = entryText.Contains("=") ? entryText.Split('=')[0].Trim() : entryText;
                    var item = new ToolStripMenuItem(entryText);
                    item.Click += (cs, ce) => { try { Clipboard.SetText(shortIdCopy); WriteLog("Copied monitor ID: " + shortIdCopy); } catch { } };
                    monitorsMenuItem.DropDownItems.Add(item);
                }
                monitorsMenuItem.DropDownItems.Add(new ToolStripSeparator());
                var idItem = new ToolStripMenuItem("Identify monitors");
                idItem.Click += (cs, ce) => { if (IdentifyMonitorsCallback != null) { try { IdentifyMonitorsCallback(); } catch { } } };
                monitorsMenuItem.DropDownItems.Add(idItem);
            }
        }

        if (fallbackMenuItem != null)
            fallbackMenuItem.Checked = manualOverride;
    }

    public void WriteLog(string message)
    {
        string entry = "[" + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + "] " + message;
        try
        {
            if (File.Exists(logPath) && new FileInfo(logPath).Length >= logMaxBytes)
            {
                string backup = logPath + ".old";
                if (File.Exists(backup)) File.Delete(backup);
                File.Move(logPath, backup);
            }
            File.AppendAllText(logPath, entry + Environment.NewLine);
        }
        catch { }
        try { Console.WriteLine(entry); } catch { }
    }

    private void SetupConfigWatcher()
    {
        try
        {
            string dir = Path.GetDirectoryName(configPath);
            string file = Path.GetFileName(configPath);
            if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir)) return;

            configWatcher = new FileSystemWatcher(dir, file);
            configWatcher.NotifyFilter = NotifyFilters.LastWrite | NotifyFilters.FileName | NotifyFilters.CreationTime;
            configWatcher.Changed += OnConfigFileChanged;
            configWatcher.Created += OnConfigFileChanged;
            configWatcher.Renamed += OnConfigFileChanged;
            configWatcher.EnableRaisingEvents = true;
        }
        catch (Exception ex) { WriteLog("WARNING: Could not watch config file: " + ex.Message); }
    }

    private void OnConfigFileChanged(object sender, FileSystemEventArgs e)
    {
        var now = DateTime.UtcNow;
        if ((now - lastConfigEventUtc).TotalMilliseconds < 250) return;
        lastConfigEventUtc = now;
        MarshalQueue("Config file changed", true, false, true);
    }

    private void SetupTrayIcon()
    {
        Icon icon = SystemIcons.Application;
        try { if (File.Exists(iconPath)) icon = new Icon(iconPath); } catch { }

        var menu = new ContextMenuStrip();
        statusMenuItem = new ToolStripMenuItem("Status: Starting...");
        statusMenuItem.Enabled = false;
        menu.Items.Add(statusMenuItem);

        monitorsMenuItem = new ToolStripMenuItem("Monitors");
        var waitingItem = new ToolStripMenuItem("Waiting for first refresh...") { Enabled = false };
        monitorsMenuItem.DropDownItems.Add(waitingItem);
        menu.Items.Add(monitorsMenuItem);
        menu.Items.Add(new ToolStripSeparator());

        var settingsItem = new ToolStripMenuItem("Settings...");
        settingsItem.Font = new Font(settingsItem.Font, FontStyle.Bold);
        settingsItem.Click += (s, e) =>
        {
            if (OpenSettingsCallback != null)
            {
                try { OpenSettingsCallback(); }
                catch (Exception ex) { WriteLog("ERROR opening Settings UI: " + ex.Message); }
            }
        };
        menu.Items.Add(settingsItem);

        var refreshItem = new ToolStripMenuItem("Refresh wallpapers now");
        refreshItem.Click += (s, e) => QueueUpdate("Manual tray refresh", true, true, true);
        menu.Items.Add(refreshItem);

        fallbackMenuItem = new ToolStripMenuItem("Force fallback wallpaper");
        fallbackMenuItem.Click += (s, e) =>
        {
            if (ToggleFallbackCallback != null)
            {
                try { ToggleFallbackCallback(!fallbackMenuItem.Checked); }
                catch (Exception ex) { WriteLog("ERROR toggling fallback mode: " + ex.Message); }
            }
        };
        menu.Items.Add(fallbackMenuItem);

        pauseMenuItem = new ToolStripMenuItem("Pause auto-switching");
        pauseMenuItem.Click += (s, e) =>
        {
            if (TogglePauseCallback != null)
            {
                bool nextState = !pauseMenuItem.Checked;
                try { TogglePauseCallback(nextState); pauseMenuItem.Checked = nextState; }
                catch (Exception ex) { WriteLog("ERROR toggling pause mode: " + ex.Message); }
            }
        };
        menu.Items.Add(pauseMenuItem);

        hideIconsMenuItem = new ToolStripMenuItem("Hide desktop icons");
        hideIconsMenuItem.Click += (s, e) =>
        {
            try
            {
                bool ok = ToggleDesktopIcons();
                if (ok)
                {
                    bool hidden = !AreDesktopIconsVisible();
                    hideIconsMenuItem.Checked = hidden;
                    WriteLog("Desktop icons " + (hidden ? "hidden" : "shown") + " from tray menu.");
                }
                else
                {
                    WriteLog("WARNING: Could not find desktop shell view to toggle icons.");
                }
            }
            catch (Exception ex) { WriteLog("ERROR toggling desktop icons: " + ex.Message); }
        };
        menu.Items.Add(hideIconsMenuItem);

        mainWallpaperMenuItem = new ToolStripMenuItem("Main monitor wallpaper");
        menu.Items.Add(mainWallpaperMenuItem);

        menu.Opening += (s, e) =>
        {
            try
            {
                if (hideIconsMenuItem != null)
                    hideIconsMenuItem.Checked = !AreDesktopIconsVisible();
                if (pauseMenuItem != null && GetPauseStateCallback != null)
                    pauseMenuItem.Checked = GetPauseStateCallback();
            }
            catch { }
            try { RebuildMainWallpaperMenu(); } catch (Exception ex) { WriteLog("ERROR building wallpaper menu: " + ex.Message); }
        };

        menu.Items.Add(new ToolStripSeparator());

        var exitItem = new ToolStripMenuItem("Exit WallShift");
        exitItem.Click += (s, e) => Close();
        menu.Items.Add(exitItem);

        trayIcon = new NotifyIcon { Icon = icon, Text = "WallShift", ContextMenuStrip = menu, Visible = true };
        var showMenuMethod = typeof(NotifyIcon).GetMethod("ShowContextMenu", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic);
        trayIcon.DoubleClick += (s, e) =>
        {
            if (OpenSettingsCallback != null)
            {
                try { OpenSettingsCallback(); }
                catch (Exception ex) { WriteLog("ERROR opening Settings UI: " + ex.Message); }
            }
        };
        trayIcon.MouseUp += (s, e) =>
        {
            if (e.Button == MouseButtons.Left && showMenuMethod != null)
            {
                try { showMenuMethod.Invoke(trayIcon, null); } catch { }
            }
        };
    }

    private void RebuildMainWallpaperMenu()
    {
        if (mainWallpaperMenuItem == null) return;
        mainWallpaperMenuItem.DropDownItems.Clear();

        string currentPath = "";
        if (GetMainWallpaperCallback != null)
        {
            try { currentPath = GetMainWallpaperCallback() ?? ""; } catch { currentPath = ""; }
        }

        string photosDir = Path.Combine(scriptDir, "Photos");
        string[][] options = (GetPresetsCallback != null ? GetPresetsCallback() : new string[0][]);
        if (options == null || options.Length == 0)
        {
            // Fallback: automatically list image/video files dropped into Photos\ until user defines custom presets in Settings.
            string[] exts = new[] { ".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif", ".mp4", ".mov", ".wmv", ".m4v" };
            var autoList = new System.Collections.Generic.List<string[]>();
            if (Directory.Exists(photosDir))
            {
                string[] files = Directory.GetFiles(photosDir);
                Array.Sort(files, StringComparer.OrdinalIgnoreCase);
                foreach (string f in files)
                {
                    string ext = Path.GetExtension(f);
                    bool ok = false;
                    foreach (string a in exts) { if (string.Equals(ext, a, StringComparison.OrdinalIgnoreCase)) { ok = true; break; } }
                    if (ok) autoList.Add(new[] { Path.GetFileNameWithoutExtension(f).Replace("&", "&&"), f });
                }
            }
            options = autoList.ToArray();
        }
        if (options == null || options.Length == 0)
        {
            var empty = new ToolStripMenuItem("No wallpapers in Photos\\ yet") { Enabled = false };
            mainWallpaperMenuItem.DropDownItems.Add(empty);
            return;
        }
        foreach (string[] opt in options)
        {
            if (opt == null || opt.Length < 2) continue;
            string label = opt[0];
            string fullPath = opt[1];
            bool exists = !string.IsNullOrWhiteSpace(fullPath) && File.Exists(fullPath);
            var item = new ToolStripMenuItem(label) { Enabled = exists };
            bool isCurrent = exists && !string.IsNullOrEmpty(currentPath) &&
                string.Equals(Path.GetFullPath(fullPath), Path.GetFullPath(currentPath), StringComparison.OrdinalIgnoreCase);
            item.Checked = isCurrent;
            string chosen = fullPath;
            item.Click += (s, e) => ApplySelectedMainWallpaper(chosen);
            mainWallpaperMenuItem.DropDownItems.Add(item);
        }
    }

    private void ApplySelectedMainWallpaper(string filePath)
    {
        if (SetMainWallpaperCallback == null || string.IsNullOrWhiteSpace(filePath)) return;
        try { SetMainWallpaperCallback(filePath); }
        catch (Exception ex) { WriteLog("ERROR setting main wallpaper: " + ex.Message); }
    }

    private void OpenShellTarget(string target)
    {
        try
        {
            if (string.IsNullOrWhiteSpace(target)) return;
            Process.Start(new ProcessStartInfo { FileName = target, UseShellExecute = true });
        }
        catch (Exception ex) { WriteLog("ERROR opening '" + target + "': " + ex.Message); }
    }

    private IntPtr RegisterInterfaceNotification(Guid interfaceGuid)
    {
        var dbi = new DEV_BROADCAST_DEVICEINTERFACE
        {
            dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE,
            dbcc_classguid = interfaceGuid,
            dbcc_name = 0
        };
        dbi.dbcc_size = Marshal.SizeOf(dbi);
        IntPtr buffer = Marshal.AllocHGlobal(dbi.dbcc_size);
        try
        {
            Marshal.StructureToPtr(dbi, buffer, true);
            return RegisterDeviceNotification(Handle, buffer, DEVICE_NOTIFY_WINDOW_HANDLE);
        }
        finally { Marshal.FreeHGlobal(buffer); }
    }

    private bool IsDisplayDeviceBroadcast(IntPtr lParam)
    {
        if (lParam == IntPtr.Zero || Marshal.ReadInt32(lParam, 4) != DBT_DEVTYP_DEVICEINTERFACE) return false;
        byte[] guidBytes = new byte[16];
        Marshal.Copy(IntPtr.Add(lParam, 12), guidBytes, 0, 16);
        Guid g = new Guid(guidBytes);
        return g == GUID_DEVINTERFACE_MONITOR || g == GUID_DISPLAY_DEVICE_ARRIVAL;
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        if (!ownsMutex) return;
        monitorNotifyHandle = RegisterInterfaceNotification(GUID_DEVINTERFACE_MONITOR);
        displayNotifyHandle = RegisterInterfaceNotification(GUID_DISPLAY_DEVICE_ARRIVAL);
    }

    protected override void OnShown(EventArgs e)
    {
        base.OnShown(e);
        if (!ownsMutex) { BeginInvoke(new Action(() => Close())); return; }
        Hide();
        WriteLog("Monitor watcher started (debounce: " + debounceMs + " ms).");
        ExecuteRefresh("Startup", true, false, false);
    }

    protected override void WndProc(ref Message m)
    {
        if (ownsMutex && !closing)
        {
            if (m.Msg == WM_DISPLAYCHANGE)
            {
                settleAttempts = 0;
                QueueUpdate("Display changed", false, false, false);
            }
            else if (m.Msg == WM_DEVICECHANGE)
            {
                long evt = m.WParam.ToInt64();
                if ((evt == DBT_DEVICEARRIVAL || evt == DBT_DEVICEREMOVECOMPLETE) && IsDisplayDeviceBroadcast(m.LParam))
                {
                    settleAttempts = 0;
                    QueueUpdate(evt == DBT_DEVICEARRIVAL ? "Monitor/display connected" : "Monitor/display disconnected", false, false, false);
                }
            }
            else if (m.Msg == WM_POWERBROADCAST && m.WParam.ToInt64() == PBT_APMRESUMEAUTO)
            {
                QueueUpdate("System resumed from sleep", true, false, false);
            }
            else if (wmTaskbarCreated != 0 && m.Msg == wmTaskbarCreated)
            {
                if (trayIcon != null) { trayIcon.Visible = false; trayIcon.Visible = true; }
                QueueUpdate("Explorer restarted", true, true, false);
            }
        }
        base.WndProc(ref m);
    }

    public void ScheduleSettleRecheck(bool needed)
    {
        if (closing || settleTimer == null) return;
        if (needed && settleAttempts < 3)
        {
            settleAttempts++;
            settleTimer.Stop();
            settleTimer.Start();
        }
        else if (!needed)
        {
            settleAttempts = 0;
            settleTimer.Stop();
        }
    }

    private void OnSettleTick(object sender, EventArgs e)
    {
        settleTimer.Stop();
        if (closing || updating) return;
        ExecuteRefresh("Display settle check", false, false, false);
    }

    private void OnAnimatedTick(object sender, EventArgs e)
    {
        if (closing || AnimatedTickCallback == null) return;
        try { AnimatedTickCallback(); } catch { }
    }

    private void OnDisplaySettingsChanged(object sender, EventArgs e)
    {
        settleAttempts = 0;
        MarshalQueue("Display settings changed", false, false, false);
    }

    private void OnNetworkAddressChanged(object sender, EventArgs e) { MarshalQueue("Network address changed", true, false, false); }
    private void OnNetworkAvailabilityChanged(object sender, NetworkAvailabilityEventArgs e) { MarshalQueue("Network availability changed: " + e.IsAvailable, true, false, false); }

    private void MarshalQueue(string reason, bool refreshNetwork, bool forceApply, bool reloadConfig)
    {
        if (closing || IsDisposed || !IsHandleCreated) return;
        try { BeginInvoke(new Action(() => QueueUpdate(reason, refreshNetwork, forceApply, reloadConfig))); } catch { }
    }

    public void QueueUpdate(string reason, bool refreshNetwork, bool forceApply, bool reloadConfig)
    {
        if (closing || !ownsMutex) return;
        pendingReason = reason;
        pendingRefreshNetwork = pendingRefreshNetwork || refreshNetwork;
        pendingForceApply = pendingForceApply || forceApply;
        pendingReloadConfig = pendingReloadConfig || reloadConfig;
        debounceTimer.Stop();
        debounceTimer.Start();
    }

    private void OnDebounceTick(object sender, EventArgs e)
    {
        debounceTimer.Stop();
        if (closing) return;
        if (updating) { debounceTimer.Start(); return; }

        string reason = pendingReason ?? "Event refresh";
        bool refreshNetwork = pendingRefreshNetwork;
        bool forceApply = pendingForceApply;
        bool reloadConfig = pendingReloadConfig;

        pendingReason = null;
        pendingRefreshNetwork = false;
        pendingForceApply = false;
        pendingReloadConfig = false;

        ExecuteRefresh(reason, refreshNetwork, forceApply, reloadConfig);
    }

    private void ExecuteRefresh(string reason, bool refreshNetwork, bool forceApply, bool reloadConfig)
    {
        if (closing || updating) return;
        updating = true;
        try
        {
            if (RefreshCallback != null) RefreshCallback(reason, refreshNetwork, forceApply, reloadConfig);
            
        }
        catch (Exception ex) { WriteLog("ERROR during refresh (" + reason + "): " + ex.Message); }
        finally { updating = false; }
    }

    protected override void OnFormClosed(FormClosedEventArgs e)
    {
        closing = true;
        try { if (debounceTimer != null) { debounceTimer.Stop(); debounceTimer.Dispose(); debounceTimer = null; } } catch { }
        try { if (settleTimer != null) { settleTimer.Stop(); settleTimer.Dispose(); settleTimer = null; } } catch { }
        try { if (animatedTimer != null) { animatedTimer.Stop(); animatedTimer.Dispose(); animatedTimer = null; } } catch { }
        try { if (configWatcher != null) { configWatcher.EnableRaisingEvents = false; configWatcher.Dispose(); configWatcher = null; } } catch { }
        try
        {
            if (monitorNotifyHandle != IntPtr.Zero) { UnregisterDeviceNotification(monitorNotifyHandle); monitorNotifyHandle = IntPtr.Zero; }
            if (displayNotifyHandle != IntPtr.Zero) { UnregisterDeviceNotification(displayNotifyHandle); displayNotifyHandle = IntPtr.Zero; }
        }
        catch { }
        Microsoft.Win32.SystemEvents.DisplaySettingsChanged -= OnDisplaySettingsChanged;
        NetworkChange.NetworkAddressChanged -= OnNetworkAddressChanged;
        NetworkChange.NetworkAvailabilityChanged -= OnNetworkAvailabilityChanged;
        if (trayIcon != null) { trayIcon.Visible = false; trayIcon.Dispose(); trayIcon = null; }
        if (launcherProcess != null) { launcherProcess.Dispose(); launcherProcess = null; }
        if (ownsMutex) { try { instanceMutex.ReleaseMutex(); } catch { } WriteLog("Monitor watcher stopped."); }
        instanceMutex.Dispose();
        base.OnFormClosed(e);
    }
}
'@

$watcherTypeName = 'WallShiftWatcherForm_' + [guid]::NewGuid().ToString('N')
$watcherSource = $watcherSource.Replace('public class WallShiftWatcherForm : Form', "public class $watcherTypeName : Form")
$watcherSource = $watcherSource.Replace('public WallShiftWatcherForm(', "public $watcherTypeName(")

Add-Type -TypeDefinition $watcherSource -ReferencedAssemblies @(
    'System.Windows.Forms',
    'System.Drawing',
    'System.Net.NetworkInformation'
)

Initialize-WallpaperInterop

$script:DesktopInterop = $null
$script:LastNetworkState = $null
$script:LastAppliedState = $null

$watcher = New-Object -TypeName $watcherTypeName -ArgumentList @(
    $ScriptDir,
    $ConfigPath,
    $LogFile,
    $script:LogMaxBytes,
    $IconPath,
    "",
    $script:DebounceMs,
    [bool]$script:Config.ShowTrayIcon
)

if (-not $watcher.OwnsMutex) { exit 0 }

try {
    $script:DesktopInterop = [WallpaperInterop.DesktopWallpaper]::Create()

    $watcher.RefreshCallback = [Action[string, bool, bool, bool]]{
        param($reason, $refreshNetwork, $forceApply, $reloadConfig)

        if ($reloadConfig) { $script:Config = Get-WallpaperSettings }

        $res = Update-WallShiftWallpapers `
            -Config $script:Config `
            -CachedNetworkState $script:LastNetworkState `
            -RefreshNetwork:$refreshNetwork `
            -ForceApply:$forceApply `
            -PreviousState $script:LastAppliedState `
            -Reason $reason `
            -Desktop $script:DesktopInterop

        $script:LastNetworkState = $res.NetworkState
        $script:LastAppliedState = $res.State
        $watcher.UpdateTrayState([bool]$res.UseFallback, [bool]$script:Config.ForceFallbackWallpaper, [string]$res.Summary)
        $watcher.ScheduleSettleRecheck([bool]$res.HadUnboundedMonitor)
        if ($reason -eq 'Startup' -or $res.Applied) {
            try { ($watcher.GetType()).GetMethod('TrimWorkingSet').Invoke($null, $null) } catch {}
        }
    }

    $watcher.ToggleFallbackCallback = [Action[bool]]{
        param($enableFallback)

        $script:Config = Get-WallpaperSettings
        $script:Config.ForceFallbackWallpaper = [bool]$enableFallback
        Save-WallpaperSettings -WallpaperSettings $script:Config
        $watcher.QueueUpdate("Tray fallback toggled ($enableFallback)", $true, $true, $false)
    }

    $watcher.OpenSettingsCallback = [Action]{
        $cfgNow = Get-WallpaperSettings
        $monInfos = Get-MonitorIdentifyList -Desktop $script:DesktopInterop
        $detected = @($monInfos | Where-Object { $_.HasBounds -and $_.ShortId -and $_.ShortId -ne 'Unknown' } | ForEach-Object { $_.Label })
        $updated = Show-WallShiftSettingsDialog -RootDir $ScriptDir -CurrentConfig $cfgNow -DetectedMonitors $detected -IconPath $IconPath -OnIdentify {
            Show-WallShiftIdentifyOverlay -MonitorInfos (Get-MonitorIdentifyList -Desktop $script:DesktopInterop)
        }
        if ($null -ne $updated) {
            $script:Config = $updated
            Save-WallpaperSettings -WallpaperSettings $updated
            $watcher.WriteLog("Settings saved from UI.")
            $watcher.QueueUpdate("Settings UI saved", $true, $true, $false)
        }
    }

    $watcher.IdentifyMonitorsCallback = [Action]{
        Show-WallShiftIdentifyOverlay -MonitorInfos (Get-MonitorIdentifyList -Desktop $script:DesktopInterop)
    }

    $watcher.GetPauseStateCallback = [Func[bool]]{
        $cfg = Get-WallpaperSettings
        return [bool]$cfg.PauseAutoSwitching
    }

    $watcher.TogglePauseCallback = [Action[bool]]{
        param($enablePause)
        $script:Config = Get-WallpaperSettings
        $script:Config.PauseAutoSwitching = [bool]$enablePause
        Save-WallpaperSettings -WallpaperSettings $script:Config
        if (-not $enablePause) { $watcher.QueueUpdate("Auto-switching resumed", $false, $true, $false) }
    }

    $watcher.GetPresetsCallback = [Func[string[][]]]{
        $cfg = Get-WallpaperSettings
        $list = New-Object System.Collections.Generic.List[string[]]
        foreach ($p in @($cfg.MainWallpaperPresets)) {
            if ($null -ne $p -and -not [string]::IsNullOrWhiteSpace([string]$p.Label) -and -not [string]::IsNullOrWhiteSpace([string]$p.Wallpaper)) {
                $resolved = Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$p.Wallpaper)
                $lbl = ([string]$p.Label).Replace('&', '&&')
                $list.Add([string[]]@($lbl, $resolved))
            }
        }
        return ,$list.ToArray()
    }

    $watcher.GetMainWallpaperCallback = [Func[string]]{
        $cfg = Get-WallpaperSettings
        return (Resolve-WallShiftAssetPath -Root $ScriptDir -PathValue ([string]$cfg.MainWallpaper))
    }

    $watcher.SetMainWallpaperCallback = [Action[string]]{
        param($selectedPath)

        if ([string]::IsNullOrWhiteSpace($selectedPath) -or -not (Test-Path -LiteralPath $selectedPath)) {
            $watcher.WriteLog("WARNING: Selected main wallpaper not found: $selectedPath")
            return
        }

        $fullSelected = [System.IO.Path]::GetFullPath($selectedPath)
        $rootPrefix = [System.IO.Path]::GetFullPath($ScriptDir).TrimEnd('\') + '\'
        $savedValue = if ($fullSelected.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
            $fullSelected.Substring($rootPrefix.Length)
        } else {
            $fullSelected
        }

        $script:Config = Get-WallpaperSettings
        $script:Config.MainWallpaper = $savedValue
        Save-WallpaperSettings -WallpaperSettings $script:Config
        $watcher.WriteLog("Main monitor wallpaper set from tray menu: $savedValue")
        $watcher.QueueUpdate("Main wallpaper changed from tray", $false, $true, $false)
    }

    $watcher.AnimatedTickCallback = [Action]{
        if (Get-Command Update-WallShiftAnimatedPlayback -ErrorAction SilentlyContinue) {
            $pauseFs = if ($null -ne $script:Config.PSObject.Properties['PauseAnimatedOnFullscreen']) { [bool]$script:Config.PauseAnimatedOnFullscreen } else { $true }
            Update-WallShiftAnimatedPlayback -PauseOnFullscreen $pauseFs
        }
    }

    $watcher.Run()
}
finally {
    if (Get-Command Stop-AllWallShiftAnimatedHosts -ErrorAction SilentlyContinue) {
        try { Stop-AllWallShiftAnimatedHosts } catch {}
    }
    if ($null -ne $script:DesktopInterop) {
        $script:DesktopInterop.Dispose()
        $script:DesktopInterop = $null
    }
}
