// Hook DLLs may remain loaded in idle external processes after unhooking.
// Keep both old images until preparation succeeds so a later failure can restore them.
var
  LumeHook64Previous, LumeHook32Previous: String;
  LumeHookInstallationDone: Boolean;

function MoveAsideHookFile(const Name: String; var Previous: String): Boolean;
var
  Path, Candidate: String;
  FindRec: TFindRec;
  Suffix: Integer;
begin
  Result := True;
  Previous := '';
  Path := ExpandConstant('{app}\' + Name);
  if FindFirst(Path + '.*.old', FindRec) then
  begin
    try
      repeat
        DeleteFile(ExpandConstant('{app}\') + FindRec.Name);
      until not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  end;
  if FileExists(Path) then
  begin
    Candidate := Path + '.' + GetDateTimeString('yyyymmddhhnnss', #0, #0);
    Suffix := 0;
    while FileExists(Candidate + '.' + IntToStr(Suffix) + '.old') do
      Suffix := Suffix + 1;
    Candidate := Candidate + '.' + IntToStr(Suffix) + '.old';
    Result := RenameFile(Path, Candidate);
    if Result then
    begin
      Previous := Candidate;
      Log('已保留待替换组件：' + Path + ' -> ' + Previous);
    end
    else
      Log('无法移开仍被占用的文件：' + Path);
  end;
end;

function RestoreMovedHookFile(const Name: String; var Previous: String;
  const OnlyIfMissing: Boolean): Boolean;
var
  Path: String;
begin
  Result := True;
  if Previous = '' then Exit;
  Path := ExpandConstant('{app}\' + Name);
  { Do not overwrite a component created by another process during preparation. }
  if FileExists(Path) then
  begin
    Result := OnlyIfMissing;
    if OnlyIfMissing then
      Log('原路径已有组件，保留现有文件和旧组件备份：' + Path)
    else
      Log('无法恢复旧组件，目标文件已存在：' + Previous + ' -> ' + Path);
  end
  else
  begin
    Result := RenameFile(Previous, Path);
    if Result then
      Log('安装准备失败，已恢复旧组件：' + Previous + ' -> ' + Path)
    else
      Log('安装准备失败，无法恢复旧组件，原文件仍保留在：' + Previous);
  end;
  if Result then Previous := '';
end;

function RestoreLumeHookFiles(const OnlyIfMissing: Boolean): Boolean;
var
  Restored32, Restored64: Boolean;
begin
  Restored32 := RestoreMovedHookFile('LumeMinimizeHook32.dll',
    LumeHook32Previous, OnlyIfMissing);
  Restored64 := RestoreMovedHookFile('LumeMinimizeHook64.dll',
    LumeHook64Previous, OnlyIfMissing);
  Result := Restored32 and Restored64;
end;

function PrepareLumeInstallation: String;
var
  ResultCode: Integer;
begin
  Result := '';
  ResultCode := -1;
  { Another PrepareToInstall handler may have failed after our previous attempt. }
  if not RestoreLumeHookFiles(True) then
  begin
    Result := '无法恢复上次安装准备时保留的组件，请重试安装。';
    Exit;
  end;
  LumeHookInstallationDone := False;
  Log('正在关闭此安装目录中的旧版 Lume。');
  try
    ExtractTemporaryFile('LumeSetupShutdown.exe');
    if not Exec(ExpandConstant('{tmp}\LumeSetupShutdown.exe'),
      '--directory "' + ExpandConstant('{app}\.') + '"',
      ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      Result := '无法启动 Lume 退出工具，请重试安装。'
    else if ResultCode = 2 then
      Result := '无法验证此安装目录，请选择有效的安装文件夹后重试。安装文件尚未更改。'
    else if (ResultCode <> 0) and (ResultCode <> 10) then
      Result := '未能关闭此安装目录中的 Lume，请退出旧版后重试。安装文件尚未更改。';
    Log('Lume 退出工具结果：' + IntToStr(ResultCode));
    if Result = '' then
    begin
      if not MoveAsideHookFile('LumeMinimizeHook64.dll', LumeHook64Previous) then
        Result := '无法替换仍被占用的动画组件，请稍后重试。';
      if (Result = '') and not MoveAsideHookFile('LumeMinimizeHook32.dll', LumeHook32Previous) then
        Result := '无法替换仍被占用的动画组件，请稍后重试。';
    end;
  except
    Log(GetExceptionMessage);
    Result := '无法运行 Lume 退出工具，请重试安装。';
  end;
  if Result <> '' then
  begin
    if not RestoreLumeHookFiles(False) then
      Result := Result + '旧组件已保留，但自动恢复失败，请重试安装。';
  end;
end;

procedure CleanupReplacedLumeHook(var Previous: String);
begin
  if Previous = '' then Exit;
  if DeleteFile(Previous) then
    Log('已清理替换完成的旧组件：' + Previous)
  else
    Log('旧组件仍被占用，保留到后续安装清理：' + Previous);
  Previous := '';
end;

<event('CurStepChanged')>
procedure LumeHookInstallStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssDone then
  begin
    LumeHookInstallationDone := True;
    CleanupReplacedLumeHook(LumeHook32Previous);
    CleanupReplacedLumeHook(LumeHook64Previous);
  end;
end;

<event('DeinitializeSetup')>
procedure RestoreLumeHooksAfterIncompleteInstall;
begin
  if LumeHookInstallationDone then Exit;
  try
    { Inno may already have copied a replacement. Never overwrite that file. }
    if not RestoreLumeHookFiles(True) then
      Log('安装未完成，部分旧组件仍保留在安装目录的 .old 文件中。');
  except
    Log('安装未完成，恢复旧组件时发生错误：' + GetExceptionMessage);
  end;
end;
