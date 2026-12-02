; MotionForge AI Models Pack (Inno Setup 6): the optional AI models,
; installed into <MotionForge Studio folder>\ai-models where the program finds
; and sets them up by itself. Built by scripts\make-release.ps1 -AiPack.

#define PackName "MotionForge AI Models Pack"
#define AppVersion "1.0.0"
#define Models "D:\devtools\models"
#define AppId "{6F1B6C1E-4C55-4D0B-9E3A-7A1D9B0C2F41}"

[Setup]
AppId={{2C8E5B7A-9D41-4F6B-8B2E-5A6C3D1E9F07}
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
OutputBaseFilename=MotionForge-AI-Models-Pack-{#AppVersion}-Setup
SetupIconFile=..\resources\icons\motionforge.ico
; The models hardly compress; a fast setting keeps building and installing quick.
Compression=lzma2/fast
SolidCompression=no
WizardStyle=modern
LicenseFile=..\packaging\ai-pack\AI-MODELS.txt
DirExistsWarning=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Models}\whisper-small\model.bin"; DestDir: "{app}\whisper-small"
Source: "{#Models}\u2net\model.onnx"; DestDir: "{app}\u2net"
Source: "{#Models}\u2netp\model.onnx"; DestDir: "{app}\u2netp"
Source: "{#Models}\m2m100\encoder.onnx"; DestDir: "{app}\m2m100"
Source: "{#Models}\m2m100\decoder.onnx"; DestDir: "{app}\m2m100"
Source: "{#Models}\m2m100\tokenizer.tsv"; DestDir: "{app}\m2m100"
Source: "{#Models}\clip\vision_model_quantized.onnx"; DestDir: "{app}\clip"
Source: "{#Models}\clip\text_model_quantized.onnx"; DestDir: "{app}\clip"
Source: "{#Models}\clip\vocab.json"; DestDir: "{app}\clip"
Source: "{#Models}\clip\merges.txt"; DestDir: "{app}\clip"
Source: "{#Models}\clip\preprocessor_config.json"; DestDir: "{app}\clip"
Source: "{#Models}\yunet\face_detection_yunet_2023mar.onnx"; DestDir: "{app}\yunet"
Source: "{#Models}\pphumanseg\human_segmentation_pphumanseg_2023mar.onnx"; DestDir: "{app}\pphumanseg"
Source: "{#Models}\voice-si-roshan\model.onnx"; DestDir: "{app}\voice-si-roshan"
Source: "{#Models}\voice-si-roshan\voice.json"; DestDir: "{app}\voice-si-roshan"
Source: "{#Models}\voice-si-sanuki\model.onnx"; DestDir: "{app}\voice-si-sanuki"
Source: "{#Models}\voice-si-sanuki\voice.json"; DestDir: "{app}\voice-si-sanuki"
Source: "..\packaging\ai-pack\AI-MODELS.txt"; DestDir: "{app}"
Source: "..\packaging\ai-pack\licenses\*"; DestDir: "{app}\licenses"

[Code]
// The MotionForge Studio folder (from its installer's record), so the models
// land where the program looks for them.
function ProgramDir(Param: String): String;
var
  Key, Dir: String;
begin
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#AppId}_is1';
  if RegQueryStringValue(HKCU, Key, 'InstallLocation', Dir) or
     RegQueryStringValue(HKLM, Key, 'InstallLocation', Dir) then
    Result := RemoveBackslashUnlessRoot(Dir)
  else
    Result := ExpandConstant('{autopf}\MotionForge Studio');
end;
