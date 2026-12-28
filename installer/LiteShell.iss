#ifndef MyAppVersion
  #define MyAppVersion "2.0.0"
#endif

[Setup]
AppId={{8F9B6E7D-3C2A-4D15-9A74-2E5C8B41D601}
AppName=LiteShell
AppVersion={#MyAppVersion}
AppPublisher=LiteShell
DefaultDirName={autopf}\LiteShell
DefaultGroupName=LiteShell
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\dist
OutputBaseFilename=LiteShell-v{#MyAppVersion}-Setup
SetupIconFile=..\assets\liteshell.ico
UninstallDisplayIcon={app}\LiteShell.exe
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
AppMutex=LiteShell_SingleInstance_Mutex
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"
Name: "startup"; Description: "Start LiteShell automatically with Windows"; GroupDescription: "Startup:"

[Files]
Source: "..\build\Release\LiteShell.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion isreadme

[Icons]
Name: "{group}\LiteShell"; Filename: "{app}\LiteShell.exe"
Name: "{autodesktop}\LiteShell"; Filename: "{app}\LiteShell.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "LiteShell"; ValueData: """{app}\LiteShell.exe"""; Flags: uninsdeletevalue; Tasks: startup

[Run]
Filename: "{app}\LiteShell.exe"; Description: "Launch LiteShell"; Flags: nowait postinstall skipifsilent

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'LiteShell');
  end;
end;
