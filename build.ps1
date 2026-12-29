# WallShift one-command build script (PowerShell 5.1)
# Requires: Inno Setup 6 (https://jrsoftware.org/isinfo.php)
[CmdletBinding()]
param(
    [string]$Version = '1.0.0'
)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$Dist = Join-Path $Root 'dist'
New-Item -ItemType Directory -Force -Path $Dist | Out-Null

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
