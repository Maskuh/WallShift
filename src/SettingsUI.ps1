# ============================================================
# SettingsUI.ps1
# Sleek full-dark WinForms Settings window for WallShift
# ============================================================

function Get-WindowsBuiltInWallpapers {
    $wpRoot = 'C:\Windows\Web\Wallpaper'
    $results = @()
    if (Test-Path -LiteralPath $wpRoot) {
        $results = @(Get-ChildItem -LiteralPath $wpRoot -Recurse -File -ErrorAction SilentlyContinue |
            Where-Object { $_.Extension -in @('.jpg', '.jpeg', '.png', '.bmp') } |
            Sort-Object FullName |
            Select-Object -ExpandProperty FullName)
    }
    return $results
}

function Initialize-WallShiftWindowInterop {
    if ('WallShiftWindowInterop' -as [type]) { return }
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class WallShiftWindowInterop
{
    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

    [DllImport("shell32.dll", SetLastError = true)]
    private static extern int SetCurrentProcessExplicitAppUserModelID([MarshalAs(UnmanagedType.LPWStr)] string appId);

    [DllImport("shell32.dll")]
    private static extern int SHGetPropertyStoreForWindow(IntPtr hwnd, ref Guid iid, [Out, MarshalAs(UnmanagedType.Interface)] out IPropertyStore propertyStore);

    [ComImport, Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPropertyStore
    {
        int GetCount(out uint cProps);
        int GetAt(uint iProp, out PROPERTYKEY pkey);
        int GetValue(ref PROPERTYKEY key, out PROPVARIANT pv);
        int SetValue(ref PROPERTYKEY key, ref PROPVARIANT pv);
        int Commit();
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct PROPERTYKEY
    {
        public Guid fmtid;
        public uint pid;
    }

    [StructLayout(LayoutKind.Explicit)]
    private struct PROPVARIANT
    {
        [FieldOffset(0)] public ushort vt;
        [FieldOffset(8)] public IntPtr pwszVal;
    }

    private const ushort VT_LPWSTR = 31;
    private static readonly Guid IID_IPropertyStore = new Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99");
    private static readonly Guid FMTID_AppUserModel = new Guid("9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3");

    public static void EnableDarkTitleBar(IntPtr hwnd)
    {
        try
        {
            int useDark = 1;
            if (DwmSetWindowAttribute(hwnd, 20, ref useDark, 4) != 0)
            {
                DwmSetWindowAttribute(hwnd, 19, ref useDark, 4);
            }
        }
        catch { }
    }

    public static void SetTaskbarIdentity(IntPtr hwnd, string appId, string displayName, string iconPath)
    {
        try
        {
            SetCurrentProcessExplicitAppUserModelID(appId);
        }
        catch { }

        IPropertyStore store = null;
        try
        {
            Guid iid = IID_IPropertyStore;
            if (SHGetPropertyStoreForWindow(hwnd, ref iid, out store) != 0 || store == null) return;

            SetStringProp(store, 5, appId);          // PKEY_AppUserModel_ID
            SetStringProp(store, 4, displayName);    // PKEY_AppUserModel_RelaunchDisplayNameResource
            if (!string.IsNullOrEmpty(iconPath))
            {
                SetStringProp(store, 3, iconPath);   // PKEY_AppUserModel_RelaunchIconResource
            }
            store.Commit();
        }
        catch { }
        finally
        {
            if (store != null) { try { Marshal.ReleaseComObject(store); } catch { } }
        }
    }

    private static void SetStringProp(IPropertyStore store, uint pid, string value)
    {
        PROPERTYKEY key = new PROPERTYKEY { fmtid = FMTID_AppUserModel, pid = pid };
        PROPVARIANT pv = new PROPVARIANT { vt = VT_LPWSTR, pwszVal = Marshal.StringToCoTaskMemUni(value) };
        try
        {
            store.SetValue(ref key, ref pv);
        }
        finally
        {
            Marshal.FreeCoTaskMem(pv.pwszVal);
        }
    }
}
'@
}

function Show-WallShiftIdentifyOverlay {
    param(
        [Parameter(Mandatory = $true)]$MonitorInfos,
        [int]$DurationMs = 2200
    )

    $active = @($MonitorInfos | Where-Object { $null -ne $_ -and $_.HasBounds -and $_.Width -gt 0 -and $_.Height -gt 0 })
    if ($active.Count -eq 0) { return }

    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing

    $overlays = New-Object System.Collections.Generic.List[System.Windows.Forms.Form]
    $fontNum  = New-Object System.Drawing.Font('Segoe UI', 24, [System.Drawing.FontStyle]::Bold)
    $fontId   = New-Object System.Drawing.Font('Segoe UI', 12, [System.Drawing.FontStyle]::Bold)
    $fontSub  = New-Object System.Drawing.Font('Segoe UI', 9.25)
    $accentPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(99, 102, 241), 2)

    $idx = 1
    foreach ($m in $active) {
        $ov = New-Object System.Windows.Forms.Form
        $ov.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
        $ov.ShowInTaskbar = $false
        $ov.TopMost = $true
        $ov.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
        $ov.BackColor = [System.Drawing.Color]::FromArgb(18, 20, 26)
        $ov.Opacity = 0.93
        $ov.Size = New-Object System.Drawing.Size(272, 118)
        $ov.Location = New-Object System.Drawing.Point(([int]$m.Left + 26), ([int]$m.Top + 26))
        $ov.Add_Paint({ param($s, $e) $e.Graphics.DrawRectangle($accentPen, 1, 1, $s.Width - 3, $s.Height - 3) })

        $lblNum = New-Object System.Windows.Forms.Label
        $lblNum.Text = "$idx"
        $lblNum.ForeColor = [System.Drawing.Color]::FromArgb(129, 140, 248)
        $lblNum.Font = $fontNum
        $lblNum.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
        $lblNum.Location = New-Object System.Drawing.Point(8, 8)
        $lblNum.Size = New-Object System.Drawing.Size(256, 44)
        $ov.Controls.Add($lblNum)

        $lblId = New-Object System.Windows.Forms.Label
        $lblId.Text = [string]$m.ShortId
        $lblId.ForeColor = [System.Drawing.Color]::FromArgb(248, 250, 252)
        $lblId.Font = $fontId
        $lblId.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
        $lblId.Location = New-Object System.Drawing.Point(8, 54)
        $lblId.Size = New-Object System.Drawing.Size(256, 26)
        $ov.Controls.Add($lblId)

        $primTxt = if ($m.IsPrimary) { ' · Primary' } else { '' }
        $lblSub = New-Object System.Windows.Forms.Label
        $lblSub.Text = "$($m.Width)x$($m.Height)$primTxt"
        $lblSub.ForeColor = [System.Drawing.Color]::FromArgb(148, 163, 184)
        $lblSub.Font = $fontSub
        $lblSub.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
        $lblSub.Location = New-Object System.Drawing.Point(8, 82)
        $lblSub.Size = New-Object System.Drawing.Size(256, 22)
        $ov.Controls.Add($lblSub)

        $ov.Show()
        $overlays.Add($ov)
        $idx++
    }

    $timer = New-Object System.Windows.Forms.Timer
    $timer.Interval = [Math]::Max(500, $DurationMs)
    $timer.Add_Tick({
        $timer.Stop()
        $timer.Dispose()
        foreach ($ov in $overlays) {
            try { $ov.Close(); $ov.Dispose() } catch {}
        }
        $fontNum.Dispose(); $fontId.Dispose(); $fontSub.Dispose(); $accentPen.Dispose()
    })
    $timer.Start()
}

function Show-WallShiftSettingsDialog {
    param(
        [Parameter(Mandatory = $true)][string]$RootDir,
        [Parameter(Mandatory = $true)]$CurrentConfig,
        [string[]]$DetectedMonitors = @(),
        [string]$IconPath = '',
        [scriptblock]$OnIdentify = $null
    )

    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
    [System.Windows.Forms.Application]::EnableVisualStyles()
    Initialize-WallShiftWindowInterop

    # Clean modern dark palette (matches violet/coral WallShift brand)
    $bgMain    = [System.Drawing.Color]::FromArgb(18, 20, 26)
    $bgPanel   = [System.Drawing.Color]::FromArgb(26, 29, 38)
    $bgInput   = [System.Drawing.Color]::FromArgb(37, 41, 52)
    $bgHeader  = [System.Drawing.Color]::FromArgb(31, 35, 45)
    $borderClr = [System.Drawing.Color]::FromArgb(56, 63, 79)
    $fgText    = [System.Drawing.Color]::FromArgb(241, 245, 249)
    $fgMuted   = [System.Drawing.Color]::FromArgb(148, 163, 184)
    $accent    = [System.Drawing.Color]::FromArgb(99, 102, 241)
    $accentTab = [System.Drawing.Color]::FromArgb(46, 51, 68)
    $selClr    = [System.Drawing.Color]::FromArgb(67, 56, 202)
    $fontMain  = New-Object System.Drawing.Font('Segoe UI', 9.25)
    $fontBold  = New-Object System.Drawing.Font('Segoe UI', 9.25, [System.Drawing.FontStyle]::Bold)
    $fontTitle = New-Object System.Drawing.Font('Segoe UI', 12.5, [System.Drawing.FontStyle]::Bold)

    function New-ImageBrowsePath([string]$initialPath) {
        $dlg = New-Object System.Windows.Forms.OpenFileDialog
        $dlg.Title = 'Select Wallpaper Image or Video'
        $dlg.Filter = 'Wallpapers & Videos (*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.mp4;*.mov;*.wmv;*.m4v)|*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.mp4;*.mov;*.wmv;*.m4v|Images (*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif)|*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif|Videos (*.mp4;*.mov;*.wmv;*.m4v)|*.mp4;*.mov;*.wmv;*.m4v|All files (*.*)|*.*'
        $photosDir = Join-Path $RootDir 'Photos'
        if (-not [string]::IsNullOrWhiteSpace($initialPath) -and (Test-Path -LiteralPath $initialPath)) {
            $dlg.InitialDirectory = Split-Path -Parent $initialPath
        } elseif (Test-Path -LiteralPath $photosDir) {
            $dlg.InitialDirectory = $photosDir
        } elseif (Test-Path -LiteralPath 'C:\Windows\Web\Wallpaper') {
            $dlg.InitialDirectory = 'C:\Windows\Web\Wallpaper'
        }
        $res = $dlg.ShowDialog()
        $chosen = if ($res -eq [System.Windows.Forms.DialogResult]::OK) { $dlg.FileName } else { $null }
        $dlg.Dispose()
        return $chosen
    }

    function ConvertTo-RelativeAssetPath([string]$fullPath) {
        if ([string]::IsNullOrWhiteSpace($fullPath)) { return '' }
        try {
            $full = [System.IO.Path]::GetFullPath($fullPath)
            $rootPrefix = [System.IO.Path]::GetFullPath($RootDir).TrimEnd('\') + '\'
            if ($full.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
                return $full.Substring($rootPrefix.Length)
            }
            return $full
        } catch {
            return $fullPath
        }
    }

    function New-DarkButton([string]$text, [int]$x, [int]$y, [int]$w, [int]$h, [bool]$primary = $false) {
        $b = New-Object System.Windows.Forms.Button
        $b.Text = $text
        $b.Location = New-Object System.Drawing.Point($x, $y)
        $b.Size = New-Object System.Drawing.Size($w, $h)
        $b.FlatStyle = [System.Windows.Forms.FlatStyle]::Flat
        $b.FlatAppearance.BorderSize = if ($primary) { 0 } else { 1 }
        $b.FlatAppearance.BorderColor = $borderClr
        $b.FlatAppearance.MouseOverBackColor = if ($primary) { [System.Drawing.Color]::FromArgb(115, 118, 245) } else { [System.Drawing.Color]::FromArgb(52, 58, 74) }
        $b.BackColor = if ($primary) { $accent } else { $bgInput }
        $b.ForeColor = $fgText
        $b.Font = if ($primary) { $fontBold } else { $fontMain }
        $b.Cursor = [System.Windows.Forms.Cursors]::Hand
        return $b
    }

    function New-Label([string]$text, [int]$x, [int]$y, [int]$w = 240, [int]$h = 22, [bool]$muted = $false, [bool]$bold = $false) {
        $l = New-Object System.Windows.Forms.Label
        $l.Text = $text
        $l.Location = New-Object System.Drawing.Point($x, $y)
        $l.Size = New-Object System.Drawing.Size($w, $h)
        $l.ForeColor = if ($muted) { $fgMuted } else { $fgText }
        $l.Font = if ($bold) { $fontBold } else { $fontMain }
        $l.BackColor = [System.Drawing.Color]::Transparent
        return $l
    }

    function New-DarkTextBox([string]$text, [int]$x, [int]$y, [int]$w) {
        $tb = New-Object System.Windows.Forms.TextBox
        $tb.Text = $text
        $tb.Location = New-Object System.Drawing.Point($x, $y)
        $tb.Size = New-Object System.Drawing.Size($w, 25)
        $tb.BackColor = $bgInput
        $tb.ForeColor = $fgText
        $tb.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
        $tb.Font = $fontMain
        return $tb
    }

    function New-DarkListView([int]$x, [int]$y, [int]$w, [int]$h) {
        $lv = New-Object System.Windows.Forms.ListView
        $lv.Location = New-Object System.Drawing.Point($x, $y)
        $lv.Size = New-Object System.Drawing.Size($w, $h)
        $lv.View = [System.Windows.Forms.View]::Details
        $lv.FullRowSelect = $true
        $lv.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
        $lv.BackColor = $bgInput
        $lv.ForeColor = $fgText
        $lv.OwnerDraw = $true
        $lv.Add_DrawColumnHeader({
            param($s, $e)
            $br = New-Object System.Drawing.SolidBrush($bgHeader)
            $e.Graphics.FillRectangle($br, $e.Bounds)
            $br.Dispose()
            $pen = New-Object System.Drawing.Pen($borderClr)
            $e.Graphics.DrawLine($pen, $e.Bounds.Right - 1, $e.Bounds.Top, $e.Bounds.Right - 1, $e.Bounds.Bottom)
            $e.Graphics.DrawLine($pen, $e.Bounds.Left, $e.Bounds.Bottom - 1, $e.Bounds.Right, $e.Bounds.Bottom - 1)
            $pen.Dispose()
            $rect = New-Object System.Drawing.Rectangle(($e.Bounds.X + 6), $e.Bounds.Y, [Math]::Max(1, $e.Bounds.Width - 10), $e.Bounds.Height)
            [System.Windows.Forms.TextRenderer]::DrawText($e.Graphics, $e.Header.Text, $fontBold, $rect, $fgMuted, ([System.Windows.Forms.TextFormatFlags]::VerticalCenter -bor [System.Windows.Forms.TextFormatFlags]::EndEllipsis))
        })
        $lv.Add_DrawItem({ param($s, $e) })
        $lv.Add_DrawSubItem({
            param($s, $e)
            $isSel = $e.Item.Selected
            $bg = if ($isSel) { $selClr } elseif (($e.ItemIndex % 2) -eq 1) { [System.Drawing.Color]::FromArgb(41, 45, 57) } else { $bgInput }
            $br = New-Object System.Drawing.SolidBrush($bg)
            $e.Graphics.FillRectangle($br, $e.Bounds)
            $br.Dispose()
            $rect = New-Object System.Drawing.Rectangle(($e.Bounds.X + 6), $e.Bounds.Y, [Math]::Max(1, $e.Bounds.Width - 10), $e.Bounds.Height)
            [System.Windows.Forms.TextRenderer]::DrawText($e.Graphics, $e.SubItem.Text, $fontMain, $rect, $fgText, ([System.Windows.Forms.TextFormatFlags]::VerticalCenter -bor [System.Windows.Forms.TextFormatFlags]::EndEllipsis))
        })
        return $lv
    }

    # Build form
    $form = New-Object System.Windows.Forms.Form
    $form.Text = 'WallShift Settings'
    $form.Size = New-Object System.Drawing.Size(676, 562)
    $form.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::FixedDialog
    $form.MaximizeBox = $false
    $form.MinimizeBox = $false
    $form.StartPosition = [System.Windows.Forms.FormStartPosition]::CenterScreen
    $form.BackColor = $bgMain
    $form.ForeColor = $fgText
    $form.Font = $fontMain
    $form.ShowInTaskbar = $true
    $resolvedIcon = if ($IconPath -and (Test-Path -LiteralPath $IconPath)) { $IconPath } else { '' }
    if ($resolvedIcon) {
        try { $form.Icon = New-Object System.Drawing.Icon($resolvedIcon) } catch {}
    }

    # Apply dark Windows title bar & dedicated WallShift taskbar identity (never grouped as PowerShell!)
    $form.Add_HandleCreated({
        [WallShiftWindowInterop]::EnableDarkTitleBar($form.Handle)
        [WallShiftWindowInterop]::SetTaskbarIdentity($form.Handle, 'WallShift.Settings', 'WallShift Settings', $resolvedIcon)
    })

    # Header
    $hdr = New-Label 'WallShift Settings' 22 14 320 28 $false $true
    $hdr.Font = $fontTitle
    $form.Controls.Add($hdr)
    $form.Controls.Add((New-Label 'Configure per-monitor wallpapers, quick presets, and optional fallback.' 22 42 580 20 $true))

    # Custom dark segmented tab bar (replaces ugly white WinForms TabControl!)
    $tabBar = New-Object System.Windows.Forms.Panel
    $tabBar.Location = New-Object System.Drawing.Point(20, 72)
    $tabBar.Size = New-Object System.Drawing.Size(620, 36)
    $tabBar.BackColor = $bgMain
    $form.Controls.Add($tabBar)

    $cardHost = New-Object System.Windows.Forms.Panel
    $cardHost.Location = New-Object System.Drawing.Point(20, 108)
    $cardHost.Size = New-Object System.Drawing.Size(620, 358)
    $cardHost.BackColor = $bgPanel
    $cardHost.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
    $form.Controls.Add($cardHost)

    $pnlDisplays = New-Object System.Windows.Forms.Panel
    $pnlDisplays.Dock = [System.Windows.Forms.DockStyle]::Fill; $pnlDisplays.BackColor = $bgPanel
    $pnlPresets = New-Object System.Windows.Forms.Panel
    $pnlPresets.Dock = [System.Windows.Forms.DockStyle]::Fill; $pnlPresets.BackColor = $bgPanel; $pnlPresets.Visible = $false
    $pnlFallback = New-Object System.Windows.Forms.Panel
    $pnlFallback.Dock = [System.Windows.Forms.DockStyle]::Fill; $pnlFallback.BackColor = $bgPanel; $pnlFallback.Visible = $false
    $cardHost.Controls.AddRange(@($pnlDisplays, $pnlPresets, $pnlFallback))

    $btnTab1 = New-DarkButton 'Displays' 0 2 140 32 $false
    $btnTab2 = New-DarkButton 'Presets & Resolutions' 146 2 180 32 $false
    $btnTab3 = New-DarkButton 'Fallback & General' 332 2 164 32 $false
    $tabButtons = @($btnTab1, $btnTab2, $btnTab3)
    $tabPanels  = @($pnlDisplays, $pnlPresets, $pnlFallback)
    foreach ($tb in $tabButtons) { $tb.FlatAppearance.BorderSize = 0; $tabBar.Controls.Add($tb) }

    $selectTab = {
        param([int]$idx)
        for ($i = 0; $i -lt 3; $i++) {
            $tabPanels[$i].Visible = ($i -eq $idx)
            $tabButtons[$i].BackColor = if ($i -eq $idx) { $bgPanel } else { $bgMain }
            $tabButtons[$i].ForeColor = if ($i -eq $idx) { $fgText } else { $fgMuted }
            $tabButtons[$i].Font = if ($i -eq $idx) { $fontBold } else { $fontMain }
        }
    }
    $btnTab1.Add_Click({ & $selectTab 0 })
    $btnTab2.Add_Click({ & $selectTab 1 })
    $btnTab3.Add_Click({ & $selectTab 2 })
    & $selectTab 0

    function ConvertFrom-MonitorLabel([string]$labelText) {
        $t = if ($labelText) { $labelText.Trim() } else { '' }
        if ($t -match '^([^\s(]+)\s*\(') { return $Matches[1] }
        return $t
    }

    function Set-WallShiftThumbPreview($picBox, $lblVid, [string]$rawPath) {
        try {
            if ($null -ne $picBox.Image) { $old = $picBox.Image; $picBox.Image = $null; $old.Dispose() }
            $fp = Resolve-WallShiftAssetPath -Root $RootDir -PathValue $rawPath
            $ext = if ($fp) { [System.IO.Path]::GetExtension($fp).ToLowerInvariant() } else { '' }
            if ($ext -in @('.mp4', '.mov', '.wmv', '.m4v')) {
                $picBox.Visible = $false
                if ($null -ne $lblVid) { $lblVid.Visible = $true }
            } else {
                if ($null -ne $lblVid) { $lblVid.Visible = $false }
                $picBox.Visible = $true
                if ($fp -and (Test-Path -LiteralPath $fp)) {
                    $bytes = [System.IO.File]::ReadAllBytes($fp)
                    $ms = New-Object System.IO.MemoryStream(,$bytes)
                    $picBox.Image = [System.Drawing.Image]::FromStream($ms)
                }
            }
        } catch {}
    }

    # ============================================================
    # TAB 1: DISPLAYS
    # ============================================================
    $pnlDisplays.Controls.Add((New-Label 'Main monitor wallpaper:' 18 14 240 20 $false $true))
    $picMainThumb = New-Object System.Windows.Forms.PictureBox
    $picMainThumb.Location = New-Object System.Drawing.Point(18, 36); $picMainThumb.Size = New-Object System.Drawing.Size(64, 36)
    $picMainThumb.SizeMode = [System.Windows.Forms.PictureBoxSizeMode]::Zoom
    $picMainThumb.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22)
    $picMainThumb.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
    $pnlDisplays.Controls.Add($picMainThumb)
    $lblMainVid = New-Label 'Video' 18 36 64 36 $true $true
    $lblMainVid.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
    $lblMainVid.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22); $lblMainVid.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle; $lblMainVid.Visible = $false
    $pnlDisplays.Controls.Add($lblMainVid)

    $txtMain = New-DarkTextBox ([string]$CurrentConfig.MainWallpaper) 90 41 414
    $txtMain.Add_TextChanged({ Set-WallShiftThumbPreview $picMainThumb $lblMainVid $txtMain.Text })
    $pnlDisplays.Controls.Add($txtMain)
    Set-WallShiftThumbPreview $picMainThumb $lblMainVid $txtMain.Text
    $btnMainBrowse = New-DarkButton 'Browse...' 512 40 90 26
    $btnMainBrowse.Add_Click({
        $p = New-ImageBrowsePath (Resolve-WallShiftAssetPath -Root $RootDir -PathValue $txtMain.Text)
        if ($p) { $txtMain.Text = ConvertTo-RelativeAssetPath $p }
    })
    $pnlDisplays.Controls.Add($btnMainBrowse)

    $pnlDisplays.Controls.Add((New-Label 'Secondary monitor wallpaper:' 18 78 260 20 $false $true))
    $picSecThumb = New-Object System.Windows.Forms.PictureBox
    $picSecThumb.Location = New-Object System.Drawing.Point(18, 100); $picSecThumb.Size = New-Object System.Drawing.Size(64, 36)
    $picSecThumb.SizeMode = [System.Windows.Forms.PictureBoxSizeMode]::Zoom
    $picSecThumb.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22)
    $picSecThumb.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
    $pnlDisplays.Controls.Add($picSecThumb)
    $lblSecVid = New-Label 'Video' 18 100 64 36 $true $true
    $lblSecVid.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
    $lblSecVid.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22); $lblSecVid.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle; $lblSecVid.Visible = $false
    $pnlDisplays.Controls.Add($lblSecVid)

    $txtSec = New-DarkTextBox ([string]$CurrentConfig.SecondaryWallpaper) 90 105 414
    $txtSec.Add_TextChanged({ Set-WallShiftThumbPreview $picSecThumb $lblSecVid $txtSec.Text })
    $pnlDisplays.Controls.Add($txtSec)
    Set-WallShiftThumbPreview $picSecThumb $lblSecVid $txtSec.Text
    $btnSecBrowse = New-DarkButton 'Browse...' 512 104 90 26
    $btnSecBrowse.Add_Click({
        $p = New-ImageBrowsePath (Resolve-WallShiftAssetPath -Root $RootDir -PathValue $txtSec.Text)
        if ($p) { $txtSec.Text = ConvertTo-RelativeAssetPath $p }
    })
    $pnlDisplays.Controls.Add($btnSecBrowse)

    $pnlDisplays.Controls.Add((New-Label 'Preferred primary monitor (optional):' 18 142 280 20 $false $true))
    $cmbPref = New-Object System.Windows.Forms.ComboBox
    $cmbPref.Location = New-Object System.Drawing.Point(18, 164)
    $cmbPref.Size = New-Object System.Drawing.Size(280, 26)
    $cmbPref.BackColor = $bgInput; $cmbPref.ForeColor = $fgText; $cmbPref.FlatStyle = [System.Windows.Forms.FlatStyle]::Flat
    [void]$cmbPref.Items.Add('(Auto)')
    $prefMatch = $null
    $prefVal = [string]$CurrentConfig.PreferredPrimaryId
    foreach ($m in $DetectedMonitors) {
        [void]$cmbPref.Items.Add($m)
        if ($prefVal -and (ConvertFrom-MonitorLabel $m) -eq $prefVal) { $prefMatch = $m }
    }
    if (-not [string]::IsNullOrWhiteSpace($prefVal)) {
        if ($prefMatch) {
            $cmbPref.SelectedItem = $prefMatch
        } else {
            [void]$cmbPref.Items.Add($prefVal)
            $cmbPref.SelectedItem = $prefVal
        }
    } else {
        $cmbPref.SelectedIndex = 0
    }
    $pnlDisplays.Controls.Add($cmbPref)
    $btnIdentify = New-DarkButton 'Identify Monitors' 308 163 136 26
    $btnIdentify.Enabled = ($null -ne $OnIdentify)
    $btnIdentify.Add_Click({ if ($null -ne $OnIdentify) { & $OnIdentify } })
    $pnlDisplays.Controls.Add($btnIdentify)
    $pnlDisplays.Controls.Add((New-Label 'Shows ID && resolution.' 454 166 150 20 $true))

    $pnlDisplays.Controls.Add((New-Label 'Per-monitor rules (TV / specific ShortId):' 18 198 340 20 $false $true))
    $lvRules = New-DarkListView 18 220 584 88
    [void]$lvRules.Columns.Add('Monitor ID', 176)
    [void]$lvRules.Columns.Add('Wallpaper', 384)
    foreach ($r in @($CurrentConfig.TvMonitorRules)) {
        if ($null -ne $r -and -not [string]::IsNullOrWhiteSpace([string]$r.ShortId)) {
            $item = New-Object System.Windows.Forms.ListViewItem([string]$r.ShortId)
            [void]$item.SubItems.Add([string]$r.Wallpaper)
            [void]$lvRules.Items.Add($item)
        }
    }
    $pnlDisplays.Controls.Add($lvRules)

    $cmbRuleId = New-Object System.Windows.Forms.ComboBox
    $cmbRuleId.Location = New-Object System.Drawing.Point(18, 316)
    $cmbRuleId.Size = New-Object System.Drawing.Size(180, 26)
    $cmbRuleId.BackColor = $bgInput; $cmbRuleId.ForeColor = $fgText; $cmbRuleId.FlatStyle = [System.Windows.Forms.FlatStyle]::Flat
    $seenRawIds = @{}
    foreach ($m in $DetectedMonitors) {
        [void]$cmbRuleId.Items.Add($m)
        $seenRawIds[(ConvertFrom-MonitorLabel $m)] = $true
    }
    foreach ($r in @($CurrentConfig.TvMonitorRules)) {
        if ($null -ne $r -and -not [string]::IsNullOrWhiteSpace([string]$r.ShortId)) {
            $rid = [string]$r.ShortId
            if (-not $seenRawIds.ContainsKey($rid)) {
                [void]$cmbRuleId.Items.Add($rid)
                $seenRawIds[$rid] = $true
            }
        }
    }
    $pnlDisplays.Controls.Add($cmbRuleId)

    $txtRuleWp = New-DarkTextBox '' 204 316 184
    $pnlDisplays.Controls.Add($txtRuleWp)

    $cmbRuleId.Add_SelectedIndexChanged({
        $selId = ConvertFrom-MonitorLabel $cmbRuleId.Text
        if (-not $selId) { return }
        foreach ($existing in $lvRules.Items) {
            if ([string]::Equals($existing.Text, $selId, [System.StringComparison]::OrdinalIgnoreCase)) {
                $txtRuleWp.Text = $existing.SubItems[1].Text
                return
            }
        }
    })

    $upsertMonitorRule = {
        $id = ConvertFrom-MonitorLabel $cmbRuleId.Text
        $wp = $txtRuleWp.Text.Trim()
        if (-not $id -or -not $wp) { return $false }
        foreach ($existing in $lvRules.Items) {
            if ([string]::Equals($existing.Text, $id, [System.StringComparison]::OrdinalIgnoreCase)) {
                $existing.SubItems[1].Text = $wp
                $cmbRuleId.Text = ''; $txtRuleWp.Text = ''
                return $true
            }
        }
        $it = New-Object System.Windows.Forms.ListViewItem($id)
        [void]$it.SubItems.Add($wp)
        [void]$lvRules.Items.Add($it)
        if (-not $seenRawIds.ContainsKey($id)) {
            [void]$cmbRuleId.Items.Add($id)
            $seenRawIds[$id] = $true
        }
        $cmbRuleId.Text = ''; $txtRuleWp.Text = ''
        return $true
    }

    $btnRuleBrowse = New-DarkButton '...' 392 315 36 26
    $btnRuleBrowse.Add_Click({
        $p = New-ImageBrowsePath $txtRuleWp.Text
        if ($p) { $txtRuleWp.Text = ConvertTo-RelativeAssetPath $p }
    })
    $pnlDisplays.Controls.Add($btnRuleBrowse)
    $btnRuleAdd = New-DarkButton 'Add' 434 315 76 26
    $btnRuleAdd.Add_Click({ [void](& $upsertMonitorRule) })
    $pnlDisplays.Controls.Add($btnRuleAdd)
    $btnRuleDel = New-DarkButton 'Remove' 516 315 86 26
    $btnRuleDel.Add_Click({
        foreach ($sel in @($lvRules.SelectedItems)) { $lvRules.Items.Remove($sel) }
    })
    $pnlDisplays.Controls.Add($btnRuleDel)

    # ============================================================
    # TAB 2: PRESETS & RESOLUTIONS
    # ============================================================
    $pnlPresets.Controls.Add((New-Label 'Tray quick-switch presets (leave empty to auto-list Photos\):' 18 14 520 20 $false $true))
    $lvPresets = New-DarkListView 18 36 584 96
    [void]$lvPresets.Columns.Add('Label', 160)
    [void]$lvPresets.Columns.Add('Wallpaper', 400)
    foreach ($p in @($CurrentConfig.MainWallpaperPresets)) {
        if ($null -ne $p -and -not [string]::IsNullOrWhiteSpace([string]$p.Label)) {
            $it = New-Object System.Windows.Forms.ListViewItem([string]$p.Label)
            [void]$it.SubItems.Add([string]$p.Wallpaper)
            [void]$lvPresets.Items.Add($it)
        }
    }
    $pnlPresets.Controls.Add($lvPresets)

    $txtPreLbl = New-DarkTextBox '' 18 140 140
    $pnlPresets.Controls.Add($txtPreLbl)
    $txtPreWp = New-DarkTextBox '' 164 140 224
    $pnlPresets.Controls.Add($txtPreWp)
    $btnPreBrowse = New-DarkButton '...' 392 139 36 26
    $btnPreBrowse.Add_Click({
        $p = New-ImageBrowsePath $txtPreWp.Text
        if ($p) {
            $txtPreWp.Text = ConvertTo-RelativeAssetPath $p
            if ([string]::IsNullOrWhiteSpace($txtPreLbl.Text)) {
                $txtPreLbl.Text = [System.IO.Path]::GetFileNameWithoutExtension($p)
            }
        }
    })
    $pnlPresets.Controls.Add($btnPreBrowse)
    $btnPreAdd = New-DarkButton 'Add' 434 139 76 26
    $btnPreAdd.Add_Click({
        $lb = $txtPreLbl.Text.Trim(); $wp = $txtPreWp.Text.Trim()
        if ($lb -and $wp) {
            $it = New-Object System.Windows.Forms.ListViewItem($lb)
            [void]$it.SubItems.Add($wp)
            [void]$lvPresets.Items.Add($it)
            $txtPreLbl.Text = ''; $txtPreWp.Text = ''
        }
    })
    $pnlPresets.Controls.Add($btnPreAdd)
    $btnPreDel = New-DarkButton 'Remove' 516 139 86 26
    $btnPreDel.Add_Click({
        foreach ($sel in @($lvPresets.SelectedItems)) { $lvPresets.Items.Remove($sel) }
    })
    $pnlPresets.Controls.Add($btnPreDel)

    $pnlPresets.Controls.Add((New-Label 'Resolution rules (e.g. portrait/landscape displays):' 18 186 480 20 $false $true))
    $lvRes = New-DarkListView 18 208 584 98
    [void]$lvRes.Columns.Add('Width', 72)
    [void]$lvRes.Columns.Add('Height', 72)
    [void]$lvRes.Columns.Add('Wallpaper', 416)
    foreach ($rr in @($CurrentConfig.ResolutionRules)) {
        if ($null -ne $rr) {
            $it = New-Object System.Windows.Forms.ListViewItem([string]$rr.Width)
            [void]$it.SubItems.Add([string]$rr.Height)
            [void]$it.SubItems.Add([string]$rr.Wallpaper)
            [void]$lvRes.Items.Add($it)
        }
    }
    $pnlPresets.Controls.Add($lvRes)

    $txtResW = New-DarkTextBox '1920' 18 316 58
    $pnlPresets.Controls.Add($txtResW)
    $pnlPresets.Controls.Add((New-Label 'x' 80 319 14 20 $true))
    $txtResH = New-DarkTextBox '1080' 94 316 58
    $pnlPresets.Controls.Add($txtResH)
    $txtResWp = New-DarkTextBox '' 160 316 228
    $pnlPresets.Controls.Add($txtResWp)
    $btnResBrowse = New-DarkButton '...' 392 315 36 26
    $btnResBrowse.Add_Click({
        $p = New-ImageBrowsePath $txtResWp.Text
        if ($p) { $txtResWp.Text = ConvertTo-RelativeAssetPath $p }
    })
    $pnlPresets.Controls.Add($btnResBrowse)
    $btnResAdd = New-DarkButton 'Add' 434 315 76 26
    $btnResAdd.Add_Click({
        $w = 0; $h = 0
        if ([int]::TryParse($txtResW.Text, [ref]$w) -and [int]::TryParse($txtResH.Text, [ref]$h) -and $w -gt 0 -and $h -gt 0 -and $txtResWp.Text.Trim()) {
            $it = New-Object System.Windows.Forms.ListViewItem([string]$w)
            [void]$it.SubItems.Add([string]$h)
            [void]$it.SubItems.Add($txtResWp.Text.Trim())
            [void]$lvRes.Items.Add($it)
            $txtResWp.Text = ''
        }
    })
    $pnlPresets.Controls.Add($btnResAdd)
    $btnResDel = New-DarkButton 'Remove' 516 315 86 26
    $btnResDel.Add_Click({
        foreach ($sel in @($lvRes.SelectedItems)) { $lvRes.Items.Remove($sel) }
    })
    $pnlPresets.Controls.Add($btnResDel)

    # ============================================================
    # TAB 3: FALLBACK & GENERAL
    # ============================================================
    $chkAutoFb = New-Object System.Windows.Forms.CheckBox
    $chkAutoFb.Text = 'Automatically switch to fallback wallpaper on Public / untrusted Wi-Fi'
    $chkAutoFb.Location = New-Object System.Drawing.Point(18, 18)
    $chkAutoFb.Size = New-Object System.Drawing.Size(560, 24)
    $chkAutoFb.Checked = if ($null -ne $CurrentConfig.PSObject.Properties['AutoFallbackOnUntrustedNetwork']) { [bool]$CurrentConfig.AutoFallbackOnUntrustedNetwork } else { $true }
    $chkAutoFb.ForeColor = $fgText
    $pnlFallback.Controls.Add($chkAutoFb)

    $pnlFallback.Controls.Add((New-Label 'Fallback wallpaper (built-in Windows wallpapers or custom):' 18 52 440 20 $false $true))
    $cmbFb = New-Object System.Windows.Forms.ComboBox
    $cmbFb.Location = New-Object System.Drawing.Point(18, 76)
    $cmbFb.Size = New-Object System.Drawing.Size(486, 26)
    $cmbFb.BackColor = $bgInput; $cmbFb.ForeColor = $fgText; $cmbFb.FlatStyle = [System.Windows.Forms.FlatStyle]::Flat
    $winWps = @(Get-WindowsBuiltInWallpapers)
    foreach ($wp in $winWps) { [void]$cmbFb.Items.Add($wp) }
    $curFb = [string]$CurrentConfig.FallbackWallpaper
    if (-not [string]::IsNullOrWhiteSpace($curFb)) {
        if (-not $cmbFb.Items.Contains($curFb)) { [void]$cmbFb.Items.Add($curFb) }
        $cmbFb.SelectedItem = $curFb
    } elseif ($cmbFb.Items.Count -gt 0) {
        $cmbFb.SelectedIndex = 0
    }
    $pnlFallback.Controls.Add($cmbFb)

    $btnFbBrowse = New-DarkButton 'Browse...' 512 75 90 26
    $btnFbBrowse.Add_Click({
        $p = New-ImageBrowsePath $cmbFb.Text
        if ($p) {
            if (-not $cmbFb.Items.Contains($p)) { [void]$cmbFb.Items.Add($p) }
            $cmbFb.SelectedItem = $p
        }
    })
    $pnlFallback.Controls.Add($btnFbBrowse)

    $picFb = New-Object System.Windows.Forms.PictureBox
    $picFb.Location = New-Object System.Drawing.Point(18, 114)
    $picFb.Size = New-Object System.Drawing.Size(224, 126)
    $picFb.SizeMode = [System.Windows.Forms.PictureBoxSizeMode]::Zoom
    $picFb.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22)
    $picFb.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
    $pnlFallback.Controls.Add($picFb)

    $lblVideoPreview = New-Label 'Animated video' 18 114 224 126 $true $true
    $lblVideoPreview.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
    $lblVideoPreview.BackColor = [System.Drawing.Color]::FromArgb(14, 16, 22)
    $lblVideoPreview.BorderStyle = [System.Windows.Forms.BorderStyle]::FixedSingle
    $lblVideoPreview.Visible = $false
    $pnlFallback.Controls.Add($lblVideoPreview)

    $updatePreview = {
        try {
            if ($null -ne $picFb.Image) { $old = $picFb.Image; $picFb.Image = $null; $old.Dispose() }
            $fp = $cmbFb.Text.Trim()
            $ext = if ($fp) { [System.IO.Path]::GetExtension($fp).ToLowerInvariant() } else { '' }
            if ($ext -in @('.mp4', '.mov', '.wmv', '.m4v')) {
                $picFb.Visible = $false
                $lblVideoPreview.Text = "Video preview plays on desktop`r`n($(Split-Path -Leaf $fp))"
                $lblVideoPreview.Visible = $true
            } else {
                $lblVideoPreview.Visible = $false
                $picFb.Visible = $true
                if ($fp -and (Test-Path -LiteralPath $fp)) {
                    $bytes = [System.IO.File]::ReadAllBytes($fp)
                    $ms = New-Object System.IO.MemoryStream(,$bytes)
                    $picFb.Image = [System.Drawing.Image]::FromStream($ms)
                }
            }
        } catch {}
    }
    $cmbFb.Add_SelectedIndexChanged($updatePreview)
    $cmbFb.Add_TextChanged($updatePreview)
    & $updatePreview

    $chkForceFb = New-Object System.Windows.Forms.CheckBox
    $chkForceFb.Text = 'Force fallback wallpaper right now'
    $chkForceFb.Location = New-Object System.Drawing.Point(262, 116)
    $chkForceFb.Size = New-Object System.Drawing.Size(340, 24)
    $chkForceFb.Checked = [bool]$CurrentConfig.ForceFallbackWallpaper
    $chkForceFb.ForeColor = $fgText
    $pnlFallback.Controls.Add($chkForceFb)

    $chkPause = New-Object System.Windows.Forms.CheckBox
    $chkPause.Text = 'Pause auto-switching'
    $chkPause.Location = New-Object System.Drawing.Point(262, 146)
    $chkPause.Size = New-Object System.Drawing.Size(340, 24)
    $chkPause.Checked = [bool]$CurrentConfig.PauseAutoSwitching
    $chkPause.ForeColor = $fgText
    $pnlFallback.Controls.Add($chkPause)

    $chkPauseFs = New-Object System.Windows.Forms.CheckBox
    $chkPauseFs.Text = 'Pause video wallpapers on fullscreen apps/games'
    $chkPauseFs.Location = New-Object System.Drawing.Point(262, 176)
    $chkPauseFs.Size = New-Object System.Drawing.Size(344, 24)
    $chkPauseFs.Checked = if ($null -ne $CurrentConfig.PSObject.Properties['PauseAnimatedOnFullscreen']) { [bool]$CurrentConfig.PauseAnimatedOnFullscreen } else { $true }
    $chkPauseFs.ForeColor = $fgText
    $pnlFallback.Controls.Add($chkPauseFs)

    $chkTray = New-Object System.Windows.Forms.CheckBox
    $chkTray.Text = 'Show system tray icon (takes effect on restart)'
    $chkTray.Location = New-Object System.Drawing.Point(262, 206)
    $chkTray.Size = New-Object System.Drawing.Size(340, 24)
    $chkTray.Checked = [bool]$CurrentConfig.ShowTrayIcon
    $chkTray.ForeColor = $fgText
    $pnlFallback.Controls.Add($chkTray)

    $pnlFallback.Controls.Add((New-Label 'Event debounce (ms):' 262 243 150 20 $false $false))
    $numDebounce = New-Object System.Windows.Forms.NumericUpDown
    $numDebounce.Location = New-Object System.Drawing.Point(414, 240)
    $numDebounce.Size = New-Object System.Drawing.Size(80, 26)
    $numDebounce.Minimum = 0; $numDebounce.Maximum = 5000
    $numDebounce.Value = [Math]::Min(5000, [Math]::Max(0, [int]$CurrentConfig.DebounceMs))
    $numDebounce.BackColor = $bgInput; $numDebounce.ForeColor = $fgText
    $pnlFallback.Controls.Add($numDebounce)

    $pnlFallback.Controls.Add((New-Label 'Supports images (.png/.jpg/.bmp/.webp/.gif) & muted looping videos (.mp4/.mov/.wmv/.m4v).' 18 286 584 20 $true))

    # Bottom action bar
    $btnOpenFolder = New-DarkButton 'Open Folder' 20 478 116 34
    $btnOpenFolder.Add_Click({
        try { Start-Process -FilePath $RootDir } catch {}
    })
    $form.Controls.Add($btnOpenFolder)

    $btnOpenLog = New-DarkButton 'Open Log' 144 478 96 34
    $btnOpenLog.Add_Click({
        $lp = Join-Path $RootDir 'WallShift.log'
        if (-not (Test-Path -LiteralPath $lp)) { $lp = Join-Path $env:LOCALAPPDATA 'WallShift\WallShift.log' }
        if (Test-Path -LiteralPath $lp) { try { Start-Process -FilePath $lp } catch {} }
    })
    $form.Controls.Add($btnOpenLog)

    $btnCancel = New-DarkButton 'Cancel' 420 478 100 34
    $btnCancel.DialogResult = [System.Windows.Forms.DialogResult]::Cancel
    $form.Controls.Add($btnCancel)

    $btnSave = New-DarkButton 'Save && Apply' 530 478 110 34 $true
    $btnSave.DialogResult = [System.Windows.Forms.DialogResult]::OK
    $form.Controls.Add($btnSave)
    $form.AcceptButton = $btnSave
    $form.CancelButton = $btnCancel

    $dialogResult = $form.ShowDialog()
    $outputConfig = $null
    if ($dialogResult -eq [System.Windows.Forms.DialogResult]::OK) {
        # Auto-commit any pending per-monitor rule typed/selected without clicking Add first
        [void](& $upsertMonitorRule)

        $tvRulesOut = @()
        foreach ($it in $lvRules.Items) {
            $tvRulesOut += [PSCustomObject]@{ ShortId = $it.Text; Wallpaper = $it.SubItems[1].Text }
        }
        $presetsOut = @()
        foreach ($it in $lvPresets.Items) {
            $presetsOut += [PSCustomObject]@{ Label = $it.Text; Wallpaper = $it.SubItems[1].Text }
        }
        $resOut = @()
        foreach ($it in $lvRes.Items) {
            $resOut += [PSCustomObject]@{ Width = [int]$it.Text; Height = [int]$it.SubItems[1].Text; Wallpaper = $it.SubItems[2].Text; Label = "$($it.Text)x$($it.SubItems[1].Text)" }
        }
        $prefOut = if ($cmbPref.SelectedIndex -le 0 -or $cmbPref.Text -eq '(Auto)') { '' } else { ConvertFrom-MonitorLabel $cmbPref.Text }

        $outputConfig = [PSCustomObject]@{
            AutoFallbackOnUntrustedNetwork = [bool]$chkAutoFb.Checked
            ForceFallbackWallpaper         = [bool]$chkForceFb.Checked
            PauseAutoSwitching             = [bool]$chkPause.Checked
            PauseAnimatedOnFullscreen      = [bool]$chkPauseFs.Checked
            FallbackWallpaper              = $cmbFb.Text.Trim()
            MainWallpaper                  = $txtMain.Text.Trim()
            SecondaryWallpaper             = $txtSec.Text.Trim()
            PreferredPrimaryId             = $prefOut
            KnownSecondaryIds              = @($CurrentConfig.KnownSecondaryIds)
            TvMonitorRules                 = $tvRulesOut
            ResolutionRules                = $resOut
            MainWallpaperPresets           = $presetsOut
            DebounceMs                     = [int]$numDebounce.Value
            ShowTrayIcon                   = [bool]$chkTray.Checked
            LogMaxBytes                    = if ($CurrentConfig.LogMaxBytes) { [int]$CurrentConfig.LogMaxBytes } else { 1048576 }
        }
    }

    if ($null -ne $picMainThumb.Image) { $picMainThumb.Image.Dispose() }
    if ($null -ne $picSecThumb.Image) { $picSecThumb.Image.Dispose() }
    if ($null -ne $picFb.Image) { $picFb.Image.Dispose() }
    $form.Dispose()
    return $outputConfig
}
