; Builds MidnightSetup.exe. installer\pack.py runs it with Stage, AppVersion and OutDir.
#ifndef Stage
  #error Stage (the folder to pack) is not set. Run installer\pack.py.
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef OutDir
  #define OutDir "."
#endif

[Setup]
#ifdef TestBuild
AppId=MidnightPackTest
#else
AppId={{B7D3E1A2-5C4F-4E8B-9A16-3F2D7C9E0B54}
#endif
AppName=Midnight
AppVersion={#AppVersion}
AppPublisher=Midnight
DefaultDirName={localappdata}\Programs\Midnight
DisableProgramGroupPage=yes
UninstallFilesDir={app}\uninstall
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.dll,*.pyd
SetupIconFile={#SourcePath}..\app\midnight.ico
UninstallDisplayIcon={app}\Midnight.exe
OutputDir={#OutDir}
OutputBaseFilename=MidnightSetup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
VersionInfoVersion={#Copy(AppVersion, 1, Pos("-", AppVersion + "-") - 1)}
VersionInfoDescription=Midnight setup

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; Flags: unchecked

; An older Midnight kept its files at the top and ran on Python
[InstallDelete]
Type: files; Name: "{app}\*.dll"
Type: files; Name: "{app}\bass*.txt"
Type: files; Name: "{app}\PHOSPHOR_LICENSE.txt"
Type: files; Name: "{app}\THIRD-PARTY.txt"
Type: files; Name: "{app}\unins000.*"
Type: filesandordirs; Name: "{app}\python"
Type: filesandordirs; Name: "{app}\engine"
Type: filesandordirs; Name: "{app}\ffmpeg"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

#ifndef TestBuild
[Icons]
Name: "{autoprograms}\Midnight"; Filename: "{app}\Midnight.exe"
Name: "{autodesktop}\Midnight"; Filename: "{app}\Midnight.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Midnight.exe"; Description: "Launch Midnight"; Flags: nowait postinstall skipifsilent

; Without /F this asks Midnight to close the normal way. Its saved music and settings stay.
[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/im Midnight.exe"; Flags: runhidden; RunOnceId: "CloseMidnight"

#endif
