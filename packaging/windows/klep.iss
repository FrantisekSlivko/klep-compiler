#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif

#ifndef RefName
  #define RefName "v0.1.0"
#endif

#ifndef StageDir
  #define StageDir "..\..\stage"
#endif

#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
AppId={{FEFE0E0A-FAFA-1234-9D8A-7E2F1A3B4C5D}
AppName=Klep Compiler
AppVersion={#AppVersion}
AppVerName=Klep Compiler {#AppVersion}
AppPublisher=Frantisek Slivko
AppPublisherURL=https://github.com/FrantisekSlivko/klep-compiler
AppSupportURL=https://github.com/FrantisekSlivko/klep-compiler/issues
DefaultDirName={autopf}\Klep
DefaultGroupName=Klep Compiler
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
LicenseFile={#StageDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=klep-{#RefName}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "addtopath"; Description: "Add Klep to PATH (recommended)"; GroupDescription: "Additional tasks:"; Flags: checkedonce

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Uninstall Klep Compiler"; Filename: "{uninstallexe}"

[Registry]
Root: HKCU; Subkey: "Environment"; ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}\bin"; Tasks: addtopath; Check: (not IsAdminInstallMode) and NeedsAddPath(ExpandConstant('{app}\bin'))
Root: HKLM; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}\bin"; Tasks: addtopath; Check: IsAdminInstallMode and NeedsAddPath(ExpandConstant('{app}\bin'))

[Code]
function GetPathRootKey(): Integer;
begin
  if IsAdminInstallMode then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function GetPathSubkey(): string;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

function NeedsAddPath(Param: string): Boolean;
var
  OrigPath: string;
begin
  if not RegQueryStringValue(GetPathRootKey(), GetPathSubkey(), 'Path', OrigPath) then
  begin
    Result := True;
    exit;
  end;
  Result := Pos(';' + Uppercase(Param) + ';', ';' + Uppercase(OrigPath) + ';') = 0;
end;

procedure RemovePath(Param: string);
var
  OrigPath: string;
  NewPath: string;
  UpperOrig: string;
  UpperParam: string;
  P: Integer;
begin
  if not RegQueryStringValue(GetPathRootKey(), GetPathSubkey(), 'Path', OrigPath) then
    exit;

  UpperOrig := ';' + Uppercase(OrigPath) + ';';
  UpperParam := ';' + Uppercase(Param) + ';';
  P := Pos(UpperParam, UpperOrig);
  if P = 0 then
    exit;

  NewPath := OrigPath;
  if P = 1 then
  begin
    Delete(NewPath, 1, Length(Param));
    if (Length(NewPath) > 0) and (NewPath[1] = ';') then
      Delete(NewPath, 1, 1);
  end
  else
  begin
    Delete(NewPath, P - 1, Length(Param) + 1);
  end;

  RegWriteExpandStringValue(GetPathRootKey(), GetPathSubkey(), 'Path', NewPath);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    RemovePath(ExpandConstant('{app}\bin'));
  end;
end;
