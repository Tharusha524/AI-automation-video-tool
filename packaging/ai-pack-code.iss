; Shared by the AI pack installers.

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
