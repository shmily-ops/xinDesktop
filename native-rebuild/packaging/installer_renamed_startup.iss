{ Included after RunKey and PreviewUninstallKey are declared.
  Call UpdateRenamedStartup only after the replacement executable is installed. }

function IsRenamedStartupTarget(const Executable: String): Boolean;
var
  Previous: String;
begin
  Result := CompareText(Executable, ExpandConstant('{app}\LumeRemake.exe')) = 0;
  if Result then Exit;
  if RegQueryStringValue(HKCU, PreviewUninstallKey, 'Inno Setup: App Path', Previous) then
    Result := CompareText(Executable, AddBackslash(Previous) + 'LumeRemake.exe') = 0;
end;

procedure UpdateRenamedRunValue(RootKey: Integer);
var
  Existing, Executable, Replacement: String;
  SuffixLength: Integer;
begin
  { Keep StartupApproved untouched. Updating an existing disabled entry's path
    must also work when its owner later enables it in Task Manager. }
  if not RegQueryStringValue(RootKey, RunKey, 'Lumedesktop', Existing) then Exit;
  { The application writes exactly one quoted path and --tray-only. }
  SuffixLength := Length('" --tray-only');
  if (Length(Existing) <= SuffixLength + 1) or (Existing[1] <> '"') or
     (Copy(Existing, Length(Existing) - SuffixLength + 1, SuffixLength) <> '" --tray-only') then Exit;
  Executable := Copy(Existing, 2, Length(Existing) - SuffixLength - 1);
  if not IsRenamedStartupTarget(Executable) then Exit;
  Replacement := '"' + ExpandConstant('{app}\LumeShell.exe') + '" --tray-only';
  if RegWriteStringValue(RootKey, RunKey, 'Lumedesktop', Replacement) then
    Log('Updated the existing Lumedesktop Run target after executable rename.')
  else
    Log('Could not update the existing Lumedesktop Run target; its value was retained.');
end;

procedure UpdateRenamedLogonTask;
var
  Scheduler, Folder, Task, Definition, Actions, Action, Principal, Registered: Variant;
  TaskName, Executable, Arguments, UserId: String;
  LogonType, Flags: Integer;
  Enabled: Boolean;
begin
  TaskName := 'Lumedesktop Startup (' + GetUserNameString + ')';
  try
    Scheduler := CreateOleObject('Schedule.Service');
    Scheduler.Connect();
    Folder := Scheduler.GetFolder('\');
    Task := Folder.GetTask(TaskName);
    Definition := Task.Definition;
    Actions := Definition.Actions;
    if Actions.Count <> 1 then Exit;
    Action := Actions.Item(1);
    { Non-executable actions have no Path and are left unchanged by the handler. }
    Executable := Action.Path;
    Arguments := Action.Arguments;
    if (Arguments <> '--tray-only') or not IsRenamedStartupTarget(Executable) then Exit;
    Principal := Definition.Principal;
    LogonType := Principal.LogonType;
    UserId := Principal.UserId;
    { Native previews use an interactive token and never store a password.
      Leave any task with a different principal mode untouched. }
    if (LogonType <> 3) or (UserId = '') then Exit;
    Enabled := Task.Enabled;
    Definition.Settings.Enabled := Enabled;
    Action.Path := ExpandConstant('{app}\LumeShell.exe');
    { Update only. Preserve existing ACLs and avoid registration triggers. }
    Flags := 4 or 16 or 32;
    if not Enabled then Flags := Flags or 8;
    Registered := Folder.RegisterTaskDefinition(TaskName, Definition, Flags,
      UserId, Null, LogonType, Null);
    Log('Updated the existing Lumedesktop logon task target after executable rename.');
  except
    Log('Lumedesktop logon task unchanged or unavailable. ' + GetExceptionMessage);
  end;
end;

procedure UpdateRenamedStartup;
begin
  if not FileExists(ExpandConstant('{app}\LumeShell.exe')) then Exit;
  UpdateRenamedRunValue(HKCU64);
  UpdateRenamedRunValue(HKCU32);
  UpdateRenamedLogonTask;
end;

procedure RetirePreviewUninstall;
var
  Previous, DisplayIcon, Uninstaller, Leaf, Formal: String;
  Index: Integer;
begin
  { Different identities create different Inno uninstall logs even in one
    directory. Retire only the preview's verified registry entry, after the
    formal installation has completely succeeded. Never run its uninstaller. }
  if not FileExists(ExpandConstant('{app}\LumeShell.exe')) then Exit;
  if not RegQueryStringValue(HKCU, PreviewUninstallKey, 'Inno Setup: App Path', Previous) or
     (CompareText(RemoveBackslashUnlessRoot(Previous),
       RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) <> 0) then Exit;
  if not RegQueryStringValue(HKCU, PreviewUninstallKey, 'DisplayIcon', DisplayIcon) then Exit;
  DisplayIcon := RemoveQuotes(DisplayIcon);
  if (CompareText(DisplayIcon, ExpandConstant('{app}\LumeRemake.exe')) <> 0) and
     (CompareText(DisplayIcon, ExpandConstant('{app}\LumeShell.exe')) <> 0) then Exit;
  if not RegQueryStringValue(HKCU, PreviewUninstallKey, 'UninstallString', Uninstaller) then Exit;
  Uninstaller := RemoveQuotes(Uninstaller);
  Leaf := ExtractFileName(Uninstaller);
  if (Length(Leaf) <> 12) or (CompareText(Copy(Leaf, 1, 5), 'unins') <> 0) or
     (CompareText(Copy(Leaf, 9, 4), '.exe') <> 0) then Exit;
  for Index := 6 to 8 do
    if (Leaf[Index] < '0') or (Leaf[Index] > '9') then Exit;
  if not FileExists(Uninstaller) or
     (CompareText(RemoveBackslashUnlessRoot(ExtractFileDir(Uninstaller)),
       RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) <> 0) then Exit;
  Formal := ExpandConstant('{uninstallexe}');
  if (CompareText(Uninstaller, Formal) = 0) or not FileExists(Formal) then Exit;
  if RegDeleteKeyIncludingSubkeys(HKCU, PreviewUninstallKey) then
    Log('Retired the same-directory preview uninstall entry after successful installation.')
  else
    Log('The preview uninstall entry could not be retired; no files were removed.');
end;
