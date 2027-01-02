#define AppIdValue "{{8F3B6E2A-4D91-4C5E-A712-90B8C3D4E5F6}"
#define AppName "WallShift"
#ifndef AppVersion
  #define AppVersion "2.4.5"
#endif

[Setup]
AppId={#AppIdValue}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=WallShift
DefaultDirName={localappdata}\Programs\WallShift
DefaultGroupName=WallShift
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline
OutputDir=..\dist
OutputBaseFilename=WallShift-Setup-{#AppVersion}
SetupIconFile=..\assets\WallShift.ico
UninstallDisplayIcon={app}\Photos\WallShift.ico
VersionInfoVersion={#AppVersion}.0
VersionInfoProductVersion={#AppVersion}.0
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: "watcher"; Description: "Start WallShift automatically at sign-in"; GroupDescription: "Background features:"; Flags: checkedonce

[Files]
Source: "..\bin\WallShift.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\bin\WallShiftVideo.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\wallshift-config.example.json"; DestDir: "{app}"; DestName: "wallshift-config.json"; Flags: onlyifdoesntexist uninsneveruninstall
Source: "..\assets\WallShift.ico"; DestDir: "{app}\Photos"; Flags: ignoreversion
Source: "..\assets\animated-placeholder.png"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\scripts\Manage-WatcherTask.ps1"; DestDir: "{app}\setup"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\WallShift\WallShift Settings"; Filename: "{app}\WallShift.exe"; Parameters: "--settings"; WorkingDir: "{app}"; IconFilename: "{app}\Photos\WallShift.ico"
Name: "{autoprograms}\WallShift\Start WallShift"; Filename: "{app}\WallShift.exe"; WorkingDir: "{app}"; IconFilename: "{app}\Photos\WallShift.ico"
Name: "{autoprograms}\WallShift\Uninstall WallShift"; Filename: "{uninstallexe}"

[Run]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\setup\Manage-WatcherTask.ps1"" -Action Register"; WorkingDir: "{app}"; StatusMsg: "Registering WallShift startup task..."; Flags: runhidden waituntilterminated runasoriginaluser; Tasks: watcher
Filename: "{app}\WallShift.exe"; WorkingDir: "{app}"; Description: "Start WallShift now"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\setup\Manage-WatcherTask.ps1"" -Action Unregister"; WorkingDir: "{app}"; Flags: runhidden waituntilterminated; RunOnceId: "WallShiftUnregisterWatcherTask"

[Code]
var
  DeleteUserData: Boolean;

function InitializeUninstall(): Boolean;
var
  Form: TSetupForm;
  InfoLabel: TNewStaticText;
  CheckBox: TNewCheckBox;
  OkButton, CancelButton: TNewButton;
begin
  DeleteUserData := False;
  Result := True;
  if UninstallSilent then Exit;

  Form := CreateCustomForm(ScaleX(380), ScaleY(165), False, False);
  try
    Form.Caption := 'Uninstall WallShift';
    Form.Position := poScreenCenter;

    InfoLabel := TNewStaticText.Create(Form);
    InfoLabel.Parent := Form;
    InfoLabel.Left := ScaleX(18);
    InfoLabel.Top := ScaleY(18);
    InfoLabel.Width := ScaleX(344);
    InfoLabel.AutoSize := True;
    InfoLabel.WordWrap := True;
    InfoLabel.Caption := 'WallShift will be removed from this PC.' + Chr(13) + Chr(10) +
      'By default, your config and Photos folder are kept for future reinstalls.';

    CheckBox := TNewCheckBox.Create(Form);
    CheckBox.Parent := Form;
    CheckBox.Left := ScaleX(18);
    CheckBox.Top := ScaleY(68);
    CheckBox.Width := ScaleX(344);
    CheckBox.Caption := 'Delete all user data (config, logs, and Photos folder)';
    CheckBox.Checked := False;

    OkButton := TNewButton.Create(Form);
    OkButton.Parent := Form;
    OkButton.Caption := 'Uninstall';
    OkButton.ModalResult := mrOk;
    OkButton.Default := True;
    OkButton.Left := ScaleX(198);
    OkButton.Top := ScaleY(118);
    OkButton.Width := ScaleX(78);
    OkButton.Height := ScaleY(26);

    CancelButton := TNewButton.Create(Form);
    CancelButton.Parent := Form;
    CancelButton.Caption := 'Cancel';
    CancelButton.ModalResult := mrCancel;
    CancelButton.Cancel := True;
    CancelButton.Left := ScaleX(284);
    CancelButton.Top := ScaleY(118);
    CancelButton.Width := ScaleX(78);
    CancelButton.Height := ScaleY(26);

    if Form.ShowModal() = mrOk then
    begin
      DeleteUserData := CheckBox.Checked;
      Result := True;
    end
    else
    begin
      Result := False;
    end;
  finally
    Form.Free;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
  PsExe, PsArgs: String;
begin
  if (CurStep = ssPostInstall) and WizardSilent and (not WizardIsTaskSelected('watcher')) and
     RegValueExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'WallShift') then
  begin
    PsExe := ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe');
    PsArgs := '-NoProfile -ExecutionPolicy Bypass -File "' + ExpandConstant('{app}\setup\Manage-WatcherTask.ps1') + '" -Action Register';
    Exec(PsExe, PsArgs, ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ResultCode);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  LogDir: String;
begin
  if (CurUninstallStep = usPostUninstall) and DeleteUserData then
  begin
    DeleteFile(ExpandConstant('{app}\wallshift-config.json'));
    DeleteFile(ExpandConstant('{app}\WallShift.log'));
    DeleteFile(ExpandConstant('{app}\WallShift.log.old'));
    DelTree(ExpandConstant('{app}\Photos'), True, True, True);
    DelTree(ExpandConstant('{app}'), True, True, True);
    LogDir := ExpandConstant('{localappdata}\WallShift');
    if DirExists(LogDir) then
      DelTree(LogDir, True, True, True);
  end;
end;
