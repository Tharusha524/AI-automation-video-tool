; MotionForge AI Brain Pack (Inno Setup 6): more optional AI models,
; installed into <MotionForge Studio folder>\ai-models where the program finds
; and sets them up by itself. Built by scripts\make-release.ps1 -AiPack.

#define PackName "MotionForge AI Brain Pack"
#define AppVersion "1.1.0"
#define Models "D:\devtools\models"
#define AppId "{6F1B6C1E-4C55-4D0B-9E3A-7A1D9B0C2F41}"

[Setup]
AppId={{8E4A1C2D-3B5F-4E7A-9C6D-1F2E3A4B5C6D}
AppName={#PackName}
AppVersion={#AppVersion}
AppPublisher=MotionForge
DefaultDirName={code:ProgramDir}\ai-models
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\build\release\installer
OutputBaseFilename=MotionForge-AI-Brain-Pack-{#AppVersion}-Setup
SetupIconFile=..\resources\icons\motionforge.ico
; The brain (3 GB) does not compress; it is split into pieces under 2 GB
; (the largest file a download site such as GitHub accepts).
Compression=none
DiskSpanning=yes
DiskSliceSize=1900000000
SolidCompression=no
WizardStyle=modern
LicenseFile=..\packaging\ai-brain\AI-MODELS.txt
DirExistsWarning=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Models}\qwen3.5-4b\Qwen3.5-4B-Q4_K_M.gguf"; DestDir: "{app}\qwen3.5-4b"; Flags: nocompression
Source: "..\packaging\ai-brain\AI-MODELS.txt"; DestDir: "{app}"; DestName: "AI-MODELS-ai-brain.txt"
Source: "..\packaging\ai-brain\licenses\*"; DestDir: "{app}\licenses"

#include "ai-pack-code.iss"
