# WallShift one-command build script (PowerShell 5.1)
# Requires: Inno Setup 6 (https://jrsoftware.org/isinfo.php)
[CmdletBinding()]
param(
    [string]$Version = '2.1.1'
)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$Dist = Join-Path $Root 'dist'
$Bin = Join-Path $Root 'bin'
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
New-Item -ItemType Directory -Force -Path $Bin | Out-Null

# Compile ultra-lightweight native C++ binaries (WallShiftVideo.exe + WallShift.exe)
$nativeVideoSrc = Join-Path $Root 'src\native\WallShiftVideo.cpp'
$nativeVideoExe = Join-Path $Bin 'WallShiftVideo.exe'
$nativeWatchSrc = Join-Path $Root 'src\native\WallShiftWatcher.cpp'
$nativeWatchExe = Join-Path $Bin 'WallShift.exe'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcvars = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $cand = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
        if (Test-Path $cand) { $vcvars = $cand }
    }
}
if ($vcvars) {
    $rcSrc = Join-Path $Root 'src\native\WallShift.rc'
    $resFile = Join-Path $Bin 'WallShift.res'
    $resLink = ''
    if (Test-Path $rcSrc) {
        Write-Host 'Compiling WallShift.rc icon & version resource...'
        cmd.exe /c "call `"$vcvars`" >nul && rc.exe /nologo /fo `"$resFile`" `"$rcSrc`""
        if ($LASTEXITCODE -ne 0) { throw "rc.exe failed with exit code $LASTEXITCODE" }
        $resLink = "`"$resFile`""
    }
    if (Test-Path $nativeVideoSrc) {
        Write-Host 'Compiling native WallShiftVideo.exe (D3D11 + Media Foundation)...'
        $objV = Join-Path $Bin 'WallShiftVideo.obj'
        cmd.exe /c "call `"$vcvars`" >nul && cl.exe /nologo /O2 /GL /std:c++17 /EHsc /MT /W3 `"$nativeVideoSrc`" /Fo:`"$objV`" /Fe:`"$nativeVideoExe`" /link $resLink /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF"
        if ($LASTEXITCODE -ne 0) { throw "WallShiftVideo compile failed with exit code $LASTEXITCODE" }
        Remove-Item -LiteralPath $objV -Force -ErrorAction SilentlyContinue
    }
    if (Test-Path $nativeWatchSrc) {
        Write-Host 'Compiling native WallShift.exe (Win32 watcher + tray + Settings UI)...'
        $nativeDlgSrc = Join-Path $Root 'src\native\SettingsDialog.cpp'
        $objW = Join-Path $Bin 'WallShiftWatcher.obj'
        $objD = Join-Path $Bin 'SettingsDialog.obj'
        cmd.exe /c "call `"$vcvars`" >nul && cl.exe /nologo /O2 /GL /std:c++17 /EHsc /MT /W3 /c `"$nativeWatchSrc`" /Fo:`"$objW`" && cl.exe /nologo /O2 /GL /std:c++17 /EHsc /MT /W3 /c `"$nativeDlgSrc`" /Fo:`"$objD`" && link.exe /nologo /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:`"$nativeWatchExe`" `"$objW`" `"$objD`" $resLink"
        if ($LASTEXITCODE -ne 0) { throw "WallShiftWatcher compile failed with exit code $LASTEXITCODE" }
        Remove-Item -LiteralPath $objW, $objD -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $resFile -Force -ErrorAction SilentlyContinue
} elseif (-not (Test-Path $nativeVideoExe) -or -not (Test-Path $nativeWatchExe)) {
    throw "MSVC Build Tools not found and prebuilt native binaries are missing in $Bin."
}

$iscc = @(
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1

if (-not $iscc) {
    throw "Inno Setup 6 not found. Install it from https://jrsoftware.org/isinfo.php"
}

& $iscc "/DAppVersion=$Version" (Join-Path $Root 'setup\WallShift.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }

# Generate SHA256SUMS.txt
$lines = Get-ChildItem $Dist -File -Filter '*.exe' | Sort-Object Name | ForEach-Object {
    "$((Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower())  $($_.Name)"
}
[System.IO.File]::WriteAllLines((Join-Path $Dist 'SHA256SUMS.txt'), $lines)
Write-Host "Built WallShift $Version in $Dist"
Get-Content (Join-Path $Dist 'SHA256SUMS.txt')
