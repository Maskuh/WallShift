Set WshShell = CreateObject("WScript.Shell")
Set FileSystem = CreateObject("Scripting.FileSystemObject")

WatcherScript = FileSystem.BuildPath(FileSystem.GetParentFolderName(WScript.ScriptFullName), "MonitorWatcher.ps1")
PowerShellCommand = "powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -WindowStyle Hidden -File """ & WatcherScript & """"

WshShell.Run PowerShellCommand, 0, True

Set FileSystem = Nothing
Set WshShell = Nothing
