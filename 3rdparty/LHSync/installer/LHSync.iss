; LHSync installer for Windows (Inno Setup 6).
;
; Defines (ISCC /D<name>=<value>):
;   AppVersion   version of the release, the text of VERSION (required)
;   StageDir     stage folder of `tools/package.py stage` (required)
;   OutputDir    folder that receives LHSync-Setup.exe (default: the folder of this script)
;   AppURL       address of the repository page (optional)
;
; Per-user install to %LOCALAPPDATA%\Programs\LHSync:
;   lhsync\          SteamVR driver folder, registered with vrpathreg adddriver
;   headset-parts\   every file of <StageDir>\headset-parts
;   adb\             adb.exe, AdbWinApi.dll, AdbWinUsbApi.dll, NOTICE.txt
; The installer uses no network, ends no process and edits no settings file.

#ifndef AppVersion
  #error AppVersion is not defined: ISCC /DAppVersion=<VERSION>
#endif
#ifndef StageDir
  #error StageDir is not defined: ISCC /DStageDir=<stage folder>
#endif
#ifndef OutputDir
  #define OutputDir SourcePath
#endif

[Setup]
AppId={{1D1FB62A-D6FE-48FF-9BFB-66431BC26DE3}
AppName=LHSync
AppVersion={#AppVersion}
AppVerName=LHSync {#AppVersion}
AppPublisher=CreoleVR
#ifdef AppURL
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}
AppUpdatesURL={#AppURL}/releases
#endif
AppMutex=LHSync-app
VersionInfoVersion={#AppVersion}
VersionInfoProductVersion={#AppVersion}
VersionInfoCompany=CreoleVR
VersionInfoProductName=LHSync
VersionInfoDescription=LHSync Setup
VersionInfoOriginalFileName=LHSync-Setup.exe
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\LHSync
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
OutputDir={#OutputDir}
OutputBaseFilename=LHSync-Setup
Compression=lzma2/max
SolidCompression=yes
CloseApplications=no
RestartApplications=no
UninstallDisplayName=LHSync
UninstallDisplayIcon={app}\lhsync\bin\win64\LHSync.exe
#if FileExists(AddBackslash(SourcePath) + "..\app\res\LHSync.ico")
SetupIconFile=..\app\res\LHSync.ico
#endif

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
english.SetUpHeadset=Set up a headset
english.SteamVRNotFound=SteamVR was not found. Install SteamVR and start it once.
english.SteamVRRunning=SteamVR is running. Close SteamVR.
english.VrPathRegNoStart=The command did not start:%n%1%nError %2: %3
english.VrPathRegFailed=The command ended with exit code %2:%n%1
english.RemoveData=Remove the settings, logs and recordings in %1
english.UninstallTitle=Uninstall LHSync

[InstallDelete]
; The headset parts of the installed version are replaced by those of this version.
Type: filesandordirs; Name: "{app}\headset-parts"

[Files]
Source: "{#StageDir}\lhsync\*"; DestDir: "{app}\lhsync"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\headset-parts\*"; DestDir: "{app}\headset-parts"; Flags: ignoreversion
Source: "{#StageDir}\adb\*"; DestDir: "{app}\adb"; Flags: ignoreversion
Source: "{#StageDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\third_party\*"; DestDir: "{app}\third_party"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\LHSync"; Filename: "{app}\lhsync\bin\win64\LHSync.exe"; WorkingDir: "{app}\lhsync\bin\win64"

[Run]
Filename: "{app}\lhsync\bin\win64\LHSync.exe"; Parameters: "--modules"; Description: "{cm:SetUpHeadset}"; Flags: postinstall nowait skipifsilent

[Code]
#include "vrpath.iss"

const
  OldDriverDll = 'bin\win64\driver_questlhsync.dll';

var
  RemoveDataCheck: Boolean;

function VrPathFile: String;
begin
  Result := ExpandConstant('{localappdata}\openvr\openvrpaths.vrpath');
end;

function FindVrPathReg: String;
begin
  Result := VrPathRegFromJson(ReadVrPathFile(VrPathFile));
end;

// True while a process with the image name Name runs. Reads the process list through WMI (Win32_Process).
function ProcessRunning(const Name: String): Boolean;
var
  Locator, Service, Procs: Variant;
begin
  Result := False;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Procs := Service.ExecQuery('SELECT ProcessId FROM Win32_Process WHERE Name = ''' + Name + '''');
    Result := Procs.Count > 0;
  except
    Log('Process list not readable: ' + GetExceptionMessage);
  end;
end;

// Runs `vrpathreg <Verb> "<Folder>"` with a hidden console window. Shows the command and its exit code when it
// does not start or ends with an exit code other than 0. Result: True on exit code 0.
function RunVrPathReg(const Exe, Verb, Folder: String): Boolean;
var
  Params, Command: String;
  Code: Integer;
begin
  Params := Verb + ' "' + RemoveBackslashUnlessRoot(Folder) + '"';
  Command := '"' + Exe + '" ' + Params;
  Log('Run: ' + Command);
  Result := False;
  if not Exec(Exe, Params, '', SW_HIDE, ewWaitUntilTerminated, Code) then
    SuppressibleMsgBox(FmtMessage(CustomMessage('VrPathRegNoStart'), [Command, IntToStr(Code), SysErrorMessage(Code)]),
                       mbError, MB_OK, IDOK)
  else if Code <> 0 then
    SuppressibleMsgBox(FmtMessage(CustomMessage('VrPathRegFailed'), [Command, IntToStr(Code)]), mbError, MB_OK, IDOK)
  else
    Result := True;
  Log(Format('Exit code %d', [Code]));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if FindVrPathReg = '' then
  begin
    Result := CustomMessage('SteamVRNotFound');
    Exit;
  end;
  while ProcessRunning('vrserver.exe') do
    if SuppressibleMsgBox(CustomMessage('SteamVRRunning'), mbError, MB_RETRYCANCEL, IDCANCEL) <> IDRETRY then
    begin
      Result := CustomMessage('SteamVRRunning');
      Exit;
    end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Exe, Own: String;
  Old: TStringList;
  I: Integer;
begin
  if CurStep <> ssPostInstall then
    Exit;
  Exe := FindVrPathReg;
  if Exe = '' then
  begin
    SuppressibleMsgBox(CustomMessage('SteamVRNotFound'), mbError, MB_OK, IDOK);
    Exit;
  end;
  Own := ExpandConstant('{app}\lhsync');
  RunVrPathReg(Exe, 'adddriver', Own);
  Old := TStringList.Create;
  try
    DriverFoldersWithFile(ReadVrPathFile(VrPathFile), OldDriverDll, Old);
    for I := 0 to Old.Count - 1 do
      if CompareText(Old[I], Own) <> 0 then
        RunVrPathReg(Exe, 'removedriver', Old[I]);
  finally
    Old.Free;
  end;
end;

function DataFolder: String;
begin
  Result := ExpandConstant('{localappdata}\LHSync');
end;

// Uninstall window with the check box RemoveData (off by default). Result: False when the window is cancelled.
function InitializeUninstall: Boolean;
var
  Form: TSetupForm;
  Box: TNewCheckBox;
  OkButton, CancelButton: TNewButton;
  W: Integer;
begin
  Result := True;
  RemoveDataCheck := False;
  if UninstallSilent then
    Exit;
  Form := CreateCustomForm(ScaleX(420), ScaleY(96), False, True);
  try
    Form.Caption := CustomMessage('UninstallTitle');
    Box := TNewCheckBox.Create(Form);
    Box.Parent := Form;
    Box.Left := ScaleX(12);
    Box.Top := ScaleY(14);
    Box.Width := Form.ClientWidth - ScaleX(24);
    Box.Height := ScaleY(20);
    Box.Caption := FmtMessage(CustomMessage('RemoveData'), [DataFolder]);
    Box.Checked := False;

    OkButton := TNewButton.Create(Form);
    OkButton.Parent := Form;
    OkButton.Caption := SetupMessage(msgButtonOK);
    OkButton.Top := Form.ClientHeight - ScaleY(23 + 12);
    OkButton.Height := ScaleY(23);
    OkButton.ModalResult := mrOk;
    OkButton.Default := True;

    CancelButton := TNewButton.Create(Form);
    CancelButton.Parent := Form;
    CancelButton.Caption := SetupMessage(msgButtonCancel);
    CancelButton.Top := OkButton.Top;
    CancelButton.Height := ScaleY(23);
    CancelButton.ModalResult := mrCancel;
    CancelButton.Cancel := True;

    W := Form.CalculateButtonWidth([OkButton.Caption, CancelButton.Caption]);
    OkButton.Width := W;
    CancelButton.Width := W;
    CancelButton.Left := Form.ClientWidth - ScaleX(12) - W;
    OkButton.Left := CancelButton.Left - ScaleX(6) - W;

    Form.ActiveControl := OkButton;
    Result := Form.ShowModal = mrOk;
    RemoveDataCheck := Box.Checked;
  finally
    Form.Free;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Exe: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    Exe := FindVrPathReg;
    if Exe <> '' then
      RunVrPathReg(Exe, 'removedriver', ExpandConstant('{app}\lhsync'))
    else
      Log('vrpathreg.exe not found: the driver folder stays registered');
  end
  else if (CurUninstallStep = usPostUninstall) and RemoveDataCheck then
  begin
    Log('Remove ' + DataFolder);
    DelTree(DataFolder, True, True, True);
  end;
end;
