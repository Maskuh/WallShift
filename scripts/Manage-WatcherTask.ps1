[CmdletBinding()]
param(
    [ValidateSet('Register', 'Unregister')]
    [string]$Action = 'Register'
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$NativeExe = Join-Path $Root 'WallShift.exe'
$TaskFolderPath = '\WallShift'
$TaskPath = '\WallShift\'
$TaskName = 'WallShift Watcher'
$RunKeyPath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$RunValueName = 'WallShift'

if ($Action -eq 'Unregister') {
    try {
        Remove-ItemProperty -Path $RunKeyPath -Name $RunValueName -ErrorAction SilentlyContinue
        foreach ($tryPath in @($TaskPath, '\')) {
            $Task = Get-ScheduledTask -TaskPath $tryPath -TaskName $TaskName -ErrorAction SilentlyContinue
            if ($null -ne $Task) {
                if ($Task.State -eq 'Running') {
                    Stop-ScheduledTask -TaskPath $tryPath -TaskName $TaskName
                }
                Unregister-ScheduledTask -TaskPath $tryPath -TaskName $TaskName -Confirm:$false
            }
        }
    }
    catch {
        Add-Type -AssemblyName System.Windows.Forms
        [void][System.Windows.Forms.MessageBox]::Show(
            "WallShift could not remove the watcher task. Remove it manually from Task Scheduler.`n`n$($_.Exception.Message)",
            'WallShift Uninstaller',
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Error
        )
        exit 1
    }
    exit 0
}

$User = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
$Scheduler = $null

try {
    $Scheduler = New-Object -ComObject Schedule.Service
    $Scheduler.Connect()

    try {
        $Scheduler.GetFolder($TaskFolderPath) | Out-Null
    }
    catch [System.IO.FileNotFoundException], [System.Runtime.InteropServices.COMException] {
        try {
            $Scheduler.GetFolder('\').CreateFolder($TaskFolderPath.TrimStart('\')) | Out-Null
        }
        catch {
            # Non-admin accounts may not be allowed to create top-level Task Scheduler folders; fall back to root.
            $TaskPath = '\'
        }
    }

    if (-not (Test-Path -LiteralPath $NativeExe)) {
        throw "WallShift executable not found: $NativeExe"
    }
    $TaskAction = New-ScheduledTaskAction `
        -Execute $NativeExe `
        -WorkingDirectory $Root

    $Trigger = New-ScheduledTaskTrigger -AtLogOn -User $User
    $Principal = New-ScheduledTaskPrincipal `
        -UserId $User `
        -LogonType Interactive `
        -RunLevel Limited
    $Settings = New-ScheduledTaskSettingsSet `
        -StartWhenAvailable `
        -ExecutionTimeLimit ([TimeSpan]::Zero) `
        -MultipleInstances IgnoreNew `
        -RestartCount 3 `
        -RestartInterval (New-TimeSpan -Minutes 1) `
        -AllowStartIfOnBatteries `
        -DontStopIfGoingOnBatteries
    # Default Task Scheduler priority is 7 (Below Normal), which delays logon startup behind
    # other apps and slows disk/CPU access. Use 4 (Normal) so WallShift starts immediately.
    $Settings.Priority = 4

    Register-ScheduledTask `
        -TaskName $TaskName `
        -TaskPath $TaskPath `
        -Action $TaskAction `
        -Trigger $Trigger `
        -Principal $Principal `
        -Settings $Settings `
        -Description 'Watches for monitor and network changes' `
        -Force | Out-Null

    # Also register HKCU Run so Explorer launches WallShift immediately at sign-in
    # (before Task Scheduler processes AtLogOn queues). WallShift's single-instance mutex
    # ensures zero duplicate instances if both fire.
    New-Item -Path $RunKeyPath -Force | Out-Null
    Set-ItemProperty -Path $RunKeyPath -Name $RunValueName -Value "`"$NativeExe`""

    Start-ScheduledTask -TaskPath $TaskPath -TaskName $TaskName
    Start-Sleep -Milliseconds 600
    $chk = Get-ScheduledTask -TaskPath $TaskPath -TaskName $TaskName -ErrorAction SilentlyContinue
    if ($null -ne $chk -and $chk.State -ne 'Running') {
        Start-ScheduledTask -TaskPath $TaskPath -TaskName $TaskName
    }
}
catch {
    Add-Type -AssemblyName System.Windows.Forms
    [void][System.Windows.Forms.MessageBox]::Show(
        "WallShift could not register or start the watcher task.`n`n$($_.Exception.Message)",
        'WallShift Setup',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error
    )
    exit 1
}
finally {
    if ($null -ne $Scheduler -and
        [System.Runtime.InteropServices.Marshal]::IsComObject($Scheduler)) {
        [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($Scheduler)
    }
}
