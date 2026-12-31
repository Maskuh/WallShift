[CmdletBinding()]
param(
    [ValidateSet('Register', 'Unregister')]
    [string]$Action = 'Register'
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$NativeExe = Join-Path $Root 'WallShift.exe'
$VbsPath = Join-Path $Root 'Start-MonitorWatcher.vbs'
$TaskFolderPath = '\WallShift'
$TaskPath = '\WallShift\'
$TaskName = 'WallShift Watcher'

if ($Action -eq 'Unregister') {
    try {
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

    if (Test-Path -LiteralPath $NativeExe) {
        $TaskAction = New-ScheduledTaskAction `
            -Execute $NativeExe `
            -WorkingDirectory $Root
    }
    else {
        if (-not (Test-Path -LiteralPath $VbsPath)) {
            throw "Watcher launcher not found: $NativeExe or $VbsPath"
        }
        $TaskAction = New-ScheduledTaskAction `
            -Execute (Join-Path $env:WINDIR 'System32\wscript.exe') `
            -Argument ('"{0}"' -f $VbsPath) `
            -WorkingDirectory $Root
    }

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

    Register-ScheduledTask `
        -TaskName $TaskName `
        -TaskPath $TaskPath `
        -Action $TaskAction `
        -Trigger $Trigger `
        -Principal $Principal `
        -Settings $Settings `
        -Description 'Watches for monitor and network changes' `
        -Force | Out-Null

    Start-ScheduledTask -TaskPath $TaskPath -TaskName $TaskName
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
