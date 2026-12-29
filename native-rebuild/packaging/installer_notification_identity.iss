var
  RemakeLaunchReady: Boolean;
  RemakeLaunchError: String;

function CanLaunchRemake: Boolean;
begin
  Result := RemakeLaunchReady and FileExists(ExpandConstant('{app}\LumeShell.exe'));
end;

function IsRemakeUpdate: Boolean;
begin
  Result := (ExpandConstant('{param:LUMEUPDATE|0}') = '1') and CanLaunchRemake;
end;

#ifdef SignedNotificationIdentity
procedure RegisterSignedNotificationIdentity;
var
  PackageFile: String;
  ResultCode: Integer;
begin
  PackageFile := ExpandConstant('{app}\notification-identity\Lume.NotificationIdentity.msix');
  if CompareText(GetSHA256OfFile(PackageFile), '{#NotificationIdentityPackageSha256}') <> 0 then
    RaiseException('通知身份安装文件校验失败，Lume 尚未启动。请重新下载安装包。');
  Log('Registering the verified signed notification identity as the original user before Shell launch.');
  if not ExecAsOriginalUser(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "' +
    ExpandConstant('{app}\notification-identity\Register-NotificationIdentity.ps1') +
    '" -IdentityPackagePath "' + PackageFile + '" -InstallDirectory "' + ExpandConstant('{app}') + '" -CloseRunningLume',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    RaiseException('无法启动通知身份注册程序（Windows 错误 ' + IntToStr(ResultCode) + '）。请重新安装 Lume。');
  end;
  Log('Signed notification identity registration result: ' + IntToStr(ResultCode));
  if ResultCode <> 0 then
  begin
    RaiseException('通知身份注册失败（退出码 ' + IntToStr(ResultCode) + '）。请关闭 Lume 后重试。' + #13#10 +
      '日志：%LOCALAPPDATA%\Lume\Logs\notification-identity-install.log');
  end;
  Log('notification-identity=signed-auto-registration; original-user registration completed before launch.');
end;
#endif

procedure PrepareRemakeLaunch;
begin
  RemakeLaunchReady := False;
  RemakeLaunchError := '';
  try
    #ifdef SignedNotificationIdentity
    RegisterSignedNotificationIdentity;
    #else
    Log('notification-identity=metadata-only-not-user-ready; no signed package, registration skipped, desktop fallback retained.');
    #endif
    RemakeLaunchReady := True;
  except
    RemakeLaunchError := GetExceptionMessage;
    Log('Shell launch blocked: ' + RemakeLaunchError);
    SuppressibleMsgBox(RemakeLaunchError, mbError, MB_OK, IDOK);
  end;
end;

{ Inno can otherwise return 0 after an exception in a file callback. }
function GetCustomSetupExitCode: Integer;
begin
  if RemakeLaunchReady then Result := 0 else Result := 15;
end;

<event('CurPageChanged')>
procedure RemakeIdentityFinishPage(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and (RemakeLaunchError <> '') then
  begin
    WizardForm.FinishedLabel.Caption := RemakeLaunchError;
    WizardForm.RunList.Visible := False;
  end;
end;

procedure RemoveInstalledNotificationIdentity;
var
  ResultCode: Integer;
begin
    { Remove only the current user's identity with this exact external location.
      The script preserves registrations belonging to other installs/users. }
    if FileExists(ExpandConstant('{app}\notification-identity\Remove-NotificationIdentity.ps1')) then
    begin
      if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
        '-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "' +
        ExpandConstant('{app}\notification-identity\Remove-NotificationIdentity.ps1') +
        '" -InstallDirectory "' + ExpandConstant('{app}') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
        Log('Unable to launch optional notification identity cleanup.')
      else if ResultCode <> 0 then
        Log('Optional notification identity cleanup did not complete; preserved unmatched registrations.');
    end;
end;
