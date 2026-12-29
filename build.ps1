# WallShift one-command build script (PowerShell 5.1)
# Requires: Inno Setup 6 (https://jrsoftware.org/isinfo.php)
[CmdletBinding()]
param(
    [string]$Version = '1.0.0'
)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$Dist = Join-Path $Root 'dist'
$Bin = Join-Path $Root 'bin'
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
New-Item -ItemType Directory -Force -Path $Bin | Out-Null

# Compile ultra-lightweight native C++ D3D11 + Media Foundation video host (WallShiftVideo.exe)
$nativeSrc = Join-Path $Root 'src\native\WallShiftVideo.cpp'
$nativeExe = Join-Path $Bin 'WallShiftVideo.exe'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcvars = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $cand = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
        if (Test-Path $cand) { $vcvars = $cand }
    }
}
if ($vcvars -and (Test-Path $nativeSrc)) {
    Write-Host 'Compiling native WallShiftVideo.exe (D3D11 + Media Foundation)...'
    $obj = Join-Path $Bin 'WallShiftVideo.obj'
    cmd.exe /c "call `"$vcvars`" >nul && cl.exe /nologo /O2 /GL /std:c++17 /EHsc /MT /W3 `"$nativeSrc`" /Fo:`"$obj`" /Fe:`"$nativeExe`" /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF"
    if ($LASTEXITCODE -ne 0) { throw "Native C++ compile failed with exit code $LASTEXITCODE" }
    Remove-Item -LiteralPath $obj -Force -ErrorAction SilentlyContinue
} elseif (-not (Test-Path $nativeExe)) {
    throw "MSVC Build Tools not found and $nativeExe does not exist."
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
