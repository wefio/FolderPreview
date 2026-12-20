#define Version "0.1.0"
// A running preview host may still have the previous build mapped.
#define BuildId Copy(GetSHA256OfFile(SourcePath + "build\Release\FolderPreview.dll"), 1, 12)
#define ClassId "{AB360FE3-8271-4691-AB9B-6AA5F727F89B}"
[Setup]
AppId=FolderPreview.6C3E17B9
AppName=FolderPreview (Experimental)
AppVersion={#Version}
DefaultDirName={localappdata}\Programs\FolderPreview
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
DisableProgramGroupPage=yes
OutputDir=dist
OutputBaseFilename=FolderPreview-{#Version}-x64
WizardStyle=modern
InfoBeforeFile=NOTICE.txt
CloseApplications=no
ChangesAssociations=yes
UninstallDisplayName=FolderPreview
VersionInfoVersion={#Version}.0

[Files]
Source: "build\Release\FolderPreview.dll"; DestDir: "{app}"; DestName: "FolderPreview-{#Version}-{#BuildId}.dll"; Flags: ignoreversion

[Code]
const
  Id = '{#ClassId}';
  Cls = 'Software\Classes\CLSID\' + Id;
  Server = Cls + '\InprocServer32';
  ListKey = 'Software\Microsoft\Windows\CurrentVersion\PreviewHandlers';
  Suffix = '\shellex\{8895b1c6-b41f-4c1c-a562-0d564250836f}';
  Assoc = 'Software\Classes\Directory' + Suffix;
  HostId = '{6D2B5079-2F0B-48DD-AB7F-97CEC514D30B}';
var
  OldPath: String;
  Started, Complete: Boolean;

function Matches(Key, Name, Value: String): Boolean;
var Actual: String;
begin
  Result := RegQueryStringValue(HKCU, Key, Name, Actual) and (CompareText(Actual, Value) = 0);
end;

function Conflict(Key: String): Boolean;
var Actual: String;
begin
  Result := RegValueExists(HKCR, Key + Suffix, '') and
    (not RegQueryStringValue(HKCR, Key + Suffix, '', Actual) or (CompareText(Actual, Id) <> 0));
end;

function CheckRegistration(): String;
begin
  Result := 'Another folder preview handler is registered. No changes were made.';
  if Conflict('Directory') or Conflict('Folder') then exit;
  Result := 'Existing FolderPreview registration cannot be safely updated.';
  if RegKeyExists(HKCR, 'CLSID\' + Id) or RegValueExists(HKCU, ListKey, Id) or
     RegValueExists(HKCU, Assoc, '') then begin
    if not (Matches(Cls, '', 'FolderPreview') and Matches(Cls, 'AppID', HostId) and
       Matches(Server, 'ThreadingModel', 'Apartment') and Matches(ListKey, Id, 'FolderPreview') and
       Matches(Assoc, '', Id) and RegQueryStringValue(HKCU, Server, '', OldPath) and
       (CompareText(ExtractFileDir(OldPath), ExpandConstant('{app}')) = 0)) then exit;
  end;
  Result := '';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := CheckRegistration();
end;

procedure RemoveValue(Key, Name, Value: String);
begin
  if Matches(Key, Name, Value) then begin
    RegDeleteValue(HKCU, Key, Name);
    RegDeleteKeyIfEmpty(HKCU, Key);
  end;
end;

function DllPath(): String;
begin
  Result := ExpandConstant('{app}\FolderPreview-{#Version}-{#BuildId}.dll');
end;

procedure Cleanup();
begin
  RemoveValue(Assoc, '', Id);
  RemoveValue(ListKey, Id, 'FolderPreview');
  RemoveValue(Server, '', DllPath());
  RemoveValue(Server, 'ThreadingModel', 'Apartment');
  RemoveValue(Cls, 'AppID', HostId);
  RemoveValue(Cls, '', 'FolderPreview');
end;

procedure Put(Key, Name, Value: String);
begin
  if not RegWriteStringValue(HKCU, Key, Name, Value) then
    RaiseException('Registration failed: ' + Key);
end;

procedure CurStepChanged(Step: TSetupStep);
var Error: String;
begin
  if Step = ssPostInstall then begin
    Error := CheckRegistration();
    if Error <> '' then RaiseException(Error);
    Started := True;
    Put(Cls, '', 'FolderPreview');
    Put(Cls, 'AppID', HostId);
    Put(Server, 'ThreadingModel', 'Apartment');
    Put(Server, '', DllPath());
    Put(ListKey, Id, 'FolderPreview');
    Put(Assoc, '', Id);
  end;
  if Step = ssDone then Complete := True;
end;

procedure DeinitializeSetup();
begin
  if Started and not Complete then begin
    if OldPath = '' then Cleanup()
    else if Matches(Server, '', DllPath()) then RegWriteStringValue(HKCU, Server, '', OldPath);
  end;
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
begin
  if (Step = usUninstall) and Matches(Server, '', DllPath()) then Cleanup();
end;
