; MotionForge AI Extra Pack (Inno Setup 6): more optional AI models,
; installed into <MotionForge Studio folder>\ai-models where the program finds
; and sets them up by itself. Built by scripts\make-release.ps1 -AiPack.

#define PackName "MotionForge AI Extra Pack"
#define AppVersion "1.1.0"
#define Models "D:\devtools\models"
#define AppId "{6F1B6C1E-4C55-4D0B-9E3A-7A1D9B0C2F41}"

[Setup]
AppId={{5D7C9E1F-2A4B-4C6D-8E0F-7A9B1C3D5E7F}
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
OutputBaseFilename=MotionForge-AI-Extra-Pack-{#AppVersion}-Setup
SetupIconFile=..\resources\icons\motionforge.ico
; The models hardly compress; a fast setting keeps building and installing quick.
Compression=lzma2/fast
SolidCompression=no
WizardStyle=modern
LicenseFile=..\packaging\ai-extra\AI-MODELS.txt
DirExistsWarning=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Models}\liveportrait\appearance_feature_extractor.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\motion_extractor.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\warping_spade.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\stitching.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\stitching_eye.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\stitching_lip.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\landmark.onnx"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\mask_template.png"; DestDir: "{app}\liveportrait"
Source: "{#Models}\liveportrait\LICENSE"; DestDir: "{app}\liveportrait"
Source: "{#Models}\yunet\face_detection_yunet_2023mar.onnx"; DestDir: "{app}\yunet"; Flags: onlyifdoesntexist uninsneveruninstall
Source: "{#Models}\depth-anything-v2-small\model.onnx"; DestDir: "{app}\depth-anything-v2-small"
Source: "{#Models}\depth-anything-v2-small\LICENSE"; DestDir: "{app}\depth-anything-v2-small"
Source: "{#Models}\whisper-large-turbo\model.bin"; DestDir: "{app}\whisper-large-turbo"
Source: "..\packaging\ai-extra\AI-MODELS.txt"; DestDir: "{app}"; DestName: "AI-MODELS-ai-extra.txt"
Source: "..\packaging\ai-extra\licenses\*"; DestDir: "{app}\licenses"

#include "ai-pack-code.iss"
