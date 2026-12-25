; Inno Setup Script for Ext4Dock
; Copyright (C) 2026 Mateus Cruz
; Copyright (C) 2026 VailElla / Ext4Dock contributors
; Licensed under GPL-2.0
;
; To compile this installer:
;   1. Install Inno Setup from https://jrsoftware.org/isdl.php
;   2. Run ISCC.exe installer\ext4dock.iss

#define MyAppName "Ext4Dock"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "VailElla / Ext4Dock"
#define MyAppURL "https://github.com/VailElla/Ext4Dock"
#define MyAppExeName "ext4dock.exe"
#define WinFspMsiName "winfsp-2.1.25156.msi"

[Setup]
AppId={{E4D-2026-EXT4DOCK-VAILELLA}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
OutputBaseFilename=Ext4Dock-{#MyAppVersion}-setup
SetupIconFile=..\assets\ext4windows.ico
WizardImageFile=wizard_large.bmp
WizardSmallImageFile=wizard_small.bmp
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
AppMutex=Local\Ext4DockServer
UninstallDisplayIcon={app}\{#MyAppExeName}
LicenseFile=..\LICENSE
VersionInfoVersion=1.0.0.0

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "portuguese"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "addtopath"; Description: "Add to system PATH"; GroupDescription: "System integration:"
Name: "autostart"; Description: "Start on Windows login"; GroupDescription: "System integration:"; Flags: unchecked

[Files]
Source: "..\build\ext4dock.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\winfsp-x64.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "deps\{#WinFspMsiName}"; \
    Hash: "073a70e00f77423e34bed98b86e600def93393ba5822204fac57a29324db9f7a"; \
    Flags: dontcopy noencryption
Source: "..\assets\ext4windows.ico"; DestName: "ext4dock.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; \
    ValueType: string; ValueName: "Ext4Dock"; \
    ValueData: """{app}\{#MyAppExeName}"" --server"; \
    Tasks: autostart; Flags: uninsdeletevalue

Root: HKLM; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; \
    ValueType: expandsz; ValueName: "Path"; \
    ValueData: "{olddata};{app}"; \
    Tasks: addtopath; Check: NeedsAddPath(ExpandConstant('{app}'))

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; \
    Flags: nowait postinstall skipifsilent runasoriginaluser; \
    Check: CanLaunchExt4Dock

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "quit"; \
    Flags: runhidden waituntilterminated; RunOnceId: "StopServer"

[UninstallDelete]
Type: files; Name: "{app}\debug.log"
Type: files; Name: "{app}\*.log"

[Code]
var
  WinFspRestartRequired: Boolean;

const
  WinFspRequiredVersionMS = $00020001;
  WinFspRequiredVersionLS = $62440000;

function GetWinFspInstallDir(var InstallDir: String): Boolean;
begin
  Result := RegQueryStringValue(
    HKLM, 'SOFTWARE\WinFsp', 'InstallDir', InstallDir)
    or RegQueryStringValue(
      HKLM, 'SOFTWARE\WOW6432Node\WinFsp', 'InstallDir', InstallDir);
end;

function IsWinFspCurrent: Boolean;
var
  InstallDir: String;
  DllPath: String;
  VersionMS: Cardinal;
  VersionLS: Cardinal;
begin
  Result := False;
  if not GetWinFspInstallDir(InstallDir) then
    Exit;

  DllPath := AddBackslash(InstallDir) + 'bin\winfsp-x64.dll';
  if not GetVersionNumbers(DllPath, VersionMS, VersionLS) then
    Exit;

  Result := (VersionMS > WinFspRequiredVersionMS)
    or ((VersionMS = WinFspRequiredVersionMS)
      and (VersionLS >= WinFspRequiredVersionLS));
end;

function NeedsAddPath(Param: string): boolean;
var
  OrigPath: string;
begin
  if not RegQueryStringValue(HKLM,
    'SYSTEM\CurrentControlSet\Control\Session Manager\Environment',
    'Path', OrigPath)
  then begin
    Result := True;
    exit;
  end;
  Result := Pos(';' + Param + ';', ';' + OrigPath + ';') = 0;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  MsiPath: String;
  ExitCode: Integer;
begin
  Result := '';

  if IsWinFspCurrent then begin
    Log('WinFsp 2.1.25156 or newer is already installed.');
    Exit;
  end;

  ExtractTemporaryFile('{#WinFspMsiName}');
  MsiPath := ExpandConstant('{tmp}\{#WinFspMsiName}');

  if not Exec(
    ExpandConstant('{sys}\msiexec.exe'),
    '/i "' + MsiPath + '" /qn /norestart',
    '', SW_HIDE, ewWaitUntilTerminated, ExitCode)
  then begin
    Result := 'Windows could not start the bundled WinFsp installer.';
    Exit;
  end;

  if (ExitCode <> 0) and (ExitCode <> 1641) and (ExitCode <> 3010) then begin
    Result := Format('The bundled WinFsp installer failed with Windows Installer exit code %d.', [ExitCode]);
    Exit;
  end;

  if (ExitCode = 1641) or (ExitCode = 3010) then begin
    WinFspRestartRequired := True;
    Log('WinFsp installation requested a Windows restart.');
  end;

  if (not WinFspRestartRequired) and (not IsWinFspCurrent) then
    Result := 'WinFsp installation completed, but version 2.1.25156 or newer was not detected.';
end;

function CanLaunchExt4Dock: Boolean;
begin
  Result := not WinFspRestartRequired;
end;

function NeedRestart: Boolean;
begin
  Result := WinFspRestartRequired;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Path: string;
  AppDir: string;
  P: Integer;
begin
  if CurUninstallStep = usPostUninstall then begin
    AppDir := ExpandConstant('{app}');
    if RegQueryStringValue(HKLM,
      'SYSTEM\CurrentControlSet\Control\Session Manager\Environment',
      'Path', Path) then begin
      P := Pos(';' + AppDir, Path);
      if P > 0 then begin
        Delete(Path, P, Length(';' + AppDir));
        RegWriteExpandStringValue(HKLM,
          'SYSTEM\CurrentControlSet\Control\Session Manager\Environment',
          'Path', Path);
      end;
    end;
  end;
end;
