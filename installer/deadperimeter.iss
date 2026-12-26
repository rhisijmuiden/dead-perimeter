; Dead Perimeter installer (Inno Setup 7).
;   ISCC /DAppVersion=0.5.0-test.123 /DFileVersion=0.5.0.123 /DSourceDir=<export folder> /O<out> deadperimeter.iss
; Installs for the current user only, so neither installing nor updating asks for administrator rights.
; Test and production share one AppId on purpose: installing one replaces the other.
; /relaunch=1 with a silent install starts the game again afterwards (for the in-game updater).
#ifndef AppVersion
  #error Pass /DAppVersion=...
#endif
#ifndef FileVersion
  #error Pass /DFileVersion=...
#endif
#ifndef SourceDir
  #error Pass /DSourceDir=...
#endif
#define AppName "Dead Perimeter"
#define AppExe "DeadPerimeter.exe"

[Setup]
; Never change the AppId: updates and uninstall find the installed game by it.
AppId={{5AC95549-BD85-4043-97E3-1F35178D9804}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppName}
AppPublisherURL=https://github.com/rhisijmuiden/dead-perimeter
AppSupportURL=https://github.com/rhisijmuiden/dead-perimeter/issues
VersionInfoVersion={#FileVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
SetupArchitecture=x64
MinVersion=10.0
PrivilegesRequired=lowest
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
SetupIconFile=..\game\icon.ico
WizardStyle=modern dark
Compression=lzma2/max
SolidCompression=yes
OutputBaseFilename=DeadPerimeter-Setup-{#AppVersion}
SetupMutex=DeadPerimeterSetup
CloseApplications=force
CloseApplicationsFilter=*.exe,*.dll,*.pck
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "nl"; MessagesFile: "compiler:Languages\Dutch.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; ignoreversion: switching from test back to production may install an older file version.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\{#AppExe}"; Flags: nowait skipifnotsilent; Check: RelaunchRequested

[Code]
function RelaunchRequested: Boolean;
begin
  Result := ExpandConstant('{param:relaunch|0}') = '1';
end;
