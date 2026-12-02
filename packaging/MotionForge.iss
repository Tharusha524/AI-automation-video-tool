; MotionForge Studio installer (Inno Setup 6).
; Built by scripts\make-release.ps1 from the staged folder build\release\app.

#define AppName "MotionForge Studio"
#define AppVersion "1.0.0"
#define Stage "..\build\release\app"

[Setup]
AppId={{6F1B6C1E-4C55-4D0B-9E3A-7A1D9B0C2F41}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=MotionForge
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
; Install for everyone (admin) or only for me (no admin), chosen at start.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\build\release\installer
OutputBaseFilename=MotionForge-Studio-{#AppVersion}-Setup
SetupIconFile=..\resources\icons\motionforge.ico
UninstallDisplayIcon={app}\MotionForge.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes
InfoBeforeFile=..\packaging\README-install.txt

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"
Name: "assoc"; Description: "Open .mfproj project files with {#AppName}"; GroupDescription: "Files:"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\MotionForge.exe"
Name: "{autoprograms}\{#AppName} User Guide"; Filename: "{app}\User Guide.html"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\MotionForge.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.mfproj"; ValueType: string; ValueName: ""; ValueData: "MotionForge.Project"; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\MotionForge.Project"; ValueType: string; ValueName: ""; ValueData: "MotionForge Project"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\MotionForge.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\MotionForge.exe,0"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\MotionForge.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\MotionForge.exe"" ""%1"""; Tasks: assoc

[Run]
Filename: "{app}\MotionForge.exe"; Description: "Start {#AppName}"; Flags: nowait postinstall skipifsilent

; Your projects, settings and exports are in your data folder and are kept
; when the program is uninstalled.
