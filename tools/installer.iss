; Copyright 2026 The Lumen Glass Authors
; SPDX-License-Identifier: Apache-2.0
;
; The installer, LumenGlass-<version>-Setup.exe. Built with Inno Setup 6.6 or
; later by tools/package.ps1, which passes AppVersion, SourceDir and OutputDir.
; See docs/RELEASING.md.
;
; It installs for the current user, without administrator rights. Lumen Glass
; itself asks for them once, for the refraction (docs/DWM.md).

#ifndef AppVersion
  #error Run tools/package.ps1, which sets AppVersion, SourceDir and OutputDir.
#endif

; Never change the id: it is how a new version finds the old one.
#define AppId "{7F16C81A-1843-4A7D-8106-E59B7AE34DB1}"
#define RunKey "Software\Microsoft\Windows\CurrentVersion\Run"
#define ApprovedKey "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"
#define UninstallKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\" + AppId + "_is1"

[Setup]
AppId={{#AppId}
AppName=Lumen Glass
AppVersion={#AppVersion}
AppPublisher=The Lumen Glass Authors
AppPublisherURL=https://github.com/rajeeell/lumen-glass
AppSupportURL=https://github.com/rajeeell/lumen-glass/issues
AppUpdatesURL=https://github.com/rajeeell/lumen-glass/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\LumenGlass
PrivilegesRequired=lowest
; The module runs inside Explorer, so not under Arm64's emulation.
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.22000
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousTasks=no
; PrepareToInstall frees the files itself.
CloseApplications=no
SetupMutex=LumenGlassSetup
WizardStyle=modern dynamic
SetupIconFile=..\res\lumen-glass.ico
UninstallDisplayIcon={app}\lumen-glass.exe
UninstallDisplayName=Lumen Glass
OutputDir={#OutputDir}
OutputBaseFilename=LumenGlass-{#AppVersion}-Setup
Compression=lzma2/max
SolidCompression=yes

[Messages]
ConfirmUninstall=Remove %1 from this PC?%n%nThe taskbar will restart and open File Explorer windows will close, so let file copies finish first. Windows may ask for administrator rights, to remove the part that bends the glass edges.

[Tasks]
; Only the first time: later it is the user's choice, in the settings.
Name: startup; Description: "Start Lumen Glass when I sign in"; Check: FirstInstall

[Files]
Source: "{#SourceDir}\lumen-glass.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\lumen-explorer.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\lumen-dwm-host.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\lumen-dwm.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Lumen Glass"; Filename: "{app}\lumen-glass.exe"; Parameters: "--open-settings"; Comment: "Glass for the Windows shell: open the settings"

[Registry]
; The same command Lumen Glass writes (src/core/startup.cpp).
Root: HKCU; Subkey: "{#RunKey}"; ValueType: string; ValueName: "LumenGlass"; ValueData: """{app}\lumen-glass.exe"""; Tasks: startup

[Run]
Filename: "{app}\lumen-glass.exe"; Parameters: "--open-settings"; Description: "Turn the glass on now"; Flags: nowait postinstall skipifsilent
Filename: "{app}\lumen-glass.exe"; Flags: nowait skipifnotsilent; Check: WasRunning

[Code]
var
  FirstInstallValue: Boolean;
  WasRunningValue: Boolean;

function FirstInstall: Boolean;
begin
  Result := FirstInstallValue;
end;

function WasRunning: Boolean;
begin
  Result := WasRunningValue;
end;

function InitializeSetup: Boolean;
begin
  FirstInstallValue := not RegKeyExists(HKCU, '{#UninstallKey}');
  WasRunningValue := FindWindowByClassName('LumenGlass.Controller') <> 0;
  Result := True;
end;

// Quits Lumen Glass and has the shell let go of its module.
function Unload(const Exe: String): Boolean;
var
  Code: Integer;
begin
  Result := Exec(Exe, '--unload', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := MemoTasksInfo;
  if Result <> '' then Result := Result + NewLine + NewLine;
  if WasRunningValue or not FirstInstallValue then
    Result := Result + 'Lumen Glass will close, and the taskbar will restart. Open File Explorer windows will close too, so let file copies finish first.' + NewLine + NewLine;
  Result := Result + 'When the glass turns on, Windows asks for administrator rights once, for the bent edges. If you answer No, the rest of the glass still works.';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  // The new program does it, whichever version is running and from wherever.
  ExtractTemporaryFile('lumen-glass.exe');
  if Unload(ExpandConstant('{tmp}\lumen-glass.exe')) then
    Result := ''
  else
    Result := 'Lumen Glass is still running. Right-click its icon near the clock, choose Quit, and try again.';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  // An old "disabled" choice in Task Manager would win over the box just ticked.
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('startup') then
    RegDeleteValue(HKCU, '{#ApprovedKey}', 'LumenGlass');
end;

procedure RemoveStartupEntry;
var
  Command: String;
begin
  // A copy in some other folder keeps its own.
  if RegQueryStringValue(HKCU, '{#RunKey}', 'LumenGlass', Command) and
     (Pos(Lowercase(ExpandConstant('{app}\lumen-glass.exe')), Lowercase(Command)) > 0) then
  begin
    RegDeleteValue(HKCU, '{#RunKey}', 'LumenGlass');
    RegDeleteValue(HKCU, '{#ApprovedKey}', 'LumenGlass');
  end;
end;

procedure RemoveLensHost;
var
  Code: Integer;
begin
  if not DirExists(ExpandConstant('{commonappdata}\LumenGlass')) then Exit;
  if not ShellExec('runas', ExpandConstant('{app}\lumen-dwm-host.exe'), '--uninstall --purge', '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    SuppressibleMsgBox('The part that bends the glass edges could not be removed, because it needs administrator rights. It no longer runs by itself.' + #13#10#13#10 +
      'To remove it, install Lumen Glass again, uninstall it, and answer Yes when Windows asks.', mbInformation, MB_OK, IDOK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    if not Unload(ExpandConstant('{app}\lumen-glass.exe')) then
      Log('Lumen Glass or a shell process did not end');
    RemoveStartupEntry;
    RemoveLensHost;
  end;
  if (CurUninstallStep = usPostUninstall) and DirExists(ExpandConstant('{userappdata}\LumenGlass')) then
    if SuppressibleMsgBox('Keep your Lumen Glass settings, in case you install it again?', mbConfirmation, MB_YESNO, IDYES) = IDNO then
      DelTree(ExpandConstant('{userappdata}\LumenGlass'), True, True, True);
end;
