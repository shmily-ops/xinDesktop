#define RemakeName "Lume"
; Keep the existing window identity so older native builds still share one instance.
#define RemakeStartupName "Lumedesktop"
#define RemakeAppId "Lumedesktop.Settings"

#if FileExists(RemakeBin + "\notification-identity\Lume.NotificationIdentity.msix")
  #ifndef NotificationIdentityPackageSha256
    #error Signed notification identity must have its verified hash
  #endif
  #if Len(NotificationIdentityPackageSha256) != 64
    #error Invalid notification identity package hash
  #endif
  #define SignedNotificationIdentity
#endif
#ifdef LumeCodeSigning
  #ifndef SignedNotificationIdentity
    #error A signed Lume installer requires the production notification identity
  #endif
#endif

[Setup]
#ifdef LumeCodeSigning
SignTool=LumeSign
SignedUninstaller=yes
SignedUninstallerDir={#SignedUninstallerDirectory}
SignToolRetryCount=1
#endif
AppId={{8B29B016-65A4-4F35-8F0A-F6D7B9C10101}
AppName={#RemakeName}
AppVersion={#RemakeVersion}
AppPublisher=Lume
SetupMutex=Local\Lume.Remake.Setup.v1
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
ArchitecturesAllowed=x64compatible
DefaultDirName={code:DefaultLumeDir}
DisableDirPage=no
UsePreviousAppDir=yes
UsePreviousTasks=yes
DisableProgramGroupPage=yes
DefaultGroupName=Lume
CloseApplications=no
RestartApplications=no
UninstallDisplayIcon={app}\LumeShell.exe
SetupIconFile=lume.ico
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
OutputDir={#RemakeOutput}
OutputBaseFilename=LumeSetup-{#RemakeVersion}
VersionInfoCompany=Lume
VersionInfoVersion={#RemakeVersion}
VersionInfoProductVersion={#RemakeVersion}
VersionInfoProductName={#RemakeName}
VersionInfoDescription={#RemakeName} 安装程序

[Languages]
Name: "chinesesimp"; MessagesFile: "installer-languages\ChineseSimplified.isl"

[Dirs]
; Never apply Permissions to the app or to an existing user directory.
Name: "{app}\Data"; Flags: uninsneveruninstall; BeforeInstall: CreateStorageDirectory('Data')
Name: "{app}\Wallpapers"; Flags: uninsneveruninstall; BeforeInstall: CreateStorageDirectory('Wallpapers')

[InstallDelete]
Type: files; Name: "{app}\midnight\LumeMidnight.exe"
Type: files; Name: "{app}\midnight\ORIGIN.txt"
Type: files; Name: "{app}\midnight\midnight.png"
Type: dirifempty; Name: "{app}\midnight"

[Files]
Source: "{#RemakeBin}\LumeSetupShutdown.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeGlass.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeGlass.NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMusic.NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMembershipQR.NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeIconHost.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimizeHost32.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimizeHook32.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimizeHost64.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimizeHook64.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimize.NOTICE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\LumeMinimize.SOURCES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\dock\launchpad.png"; DestDir: "{app}\ui\assets\dock"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\dock\system-tray.png"; DestDir: "{app}\ui\assets\dock"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\dock\control-center.png"; DestDir: "{app}\ui\assets\dock"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\dock\recycle-bin.png"; DestDir: "{app}\ui\assets\dock"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\lightning-1.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\the-green-and-blue-trailing-neon.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\the-green-glowing-nuclear.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\curvy-chrome.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\bubbles.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\water-5.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\green-gee-indeed.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\purple-glowing.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\hand-drawn-4.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\glowing-rgb.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\obsidian-8jan2016.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\lightning-plasma.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\internal-combustion-animated.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\hacker.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\bold-cartoon-pixel.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\animated-drawn.png"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\cursor-previews\catalog.json"; DestDir: "{app}\ui\assets\cursor-previews"; Flags: ignoreversion
#ifdef LocalDeskPetRuntime
  #ifdef LumeCodeSigning
    #error Local desk pet bundles are for unsigned acceptance builds only
  #endif
Source: "{#RemakeBin}\ui\assets\desk-pet-local\{#LocalDeskPetRuntime}.zip"; DestDir: "{app}\ui\assets\desk-pet-local"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\desk-pet-local\{#LocalDeskPetPreview}.zip"; DestDir: "{app}\ui\assets\desk-pet-local"; Flags: ignoreversion
#endif
#ifdef LocalMidnightRuntime
  #ifdef LumeCodeSigning
    #error Local Midnight bundles are for unsigned acceptance builds only
  #endif
Source: "{#RemakeBin}\ui\assets\desk-pet-local\{#LocalMidnightRuntime}.zip"; DestDir: "{app}\ui\assets\desk-pet-local"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\desk-pet-local\{#LocalMidnightPreview}.zip"; DestDir: "{app}\ui\assets\desk-pet-local"; Flags: ignoreversion
#endif
Source: "{#RemakeBin}\ui\assets\weather\locations.json"; DestDir: "{app}\ui\assets\weather"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\moments\cover.jpg"; DestDir: "{app}\ui\assets\moments"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\notifications\*.png"; DestDir: "{app}\ui\assets\notifications"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\notifications\off-work-squidward.wav"; DestDir: "{app}\ui\assets\notifications"; Flags: ignoreversion
Source: "{#RemakeBin}\ui\assets\fonts\*"; DestDir: "{app}\ui\assets\fonts"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#RemakeBin}\taskbar-runtime\*"; DestDir: "{app}\taskbar-runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#RemakeBin}\wallpaper-runtime\mpv.exe"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#RemakeBin}\wallpaper-runtime\d3dcompiler_43.dll"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#RemakeBin}\wallpaper-runtime\lume-mpv-stream.dll"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#RemakeBin}\wallpaper-runtime\VALIDATION-ONLY.txt"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion

#ifdef SignedNotificationIdentity
Source: "{#RemakeBin}\notification-identity\*"; DestDir: "{app}\notification-identity"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#RemakeBin}\Assets\*.png"; DestDir: "{app}\Assets"; Flags: ignoreversion
#endif
; The silent [Run] entry precedes ssPostInstall. Install the Shell last so its
; identity, registration scripts and external logos are all in place first.
Source: "{#RemakeBin}\LumeShell.exe"; DestDir: "{app}"; Flags: ignoreversion; AfterInstall: PrepareRemakeLaunch

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"

[UninstallDelete]
Type: files; Name: "{app}\LumeMinimizeHook*.dll.*.old"

[Icons]
Name: "{group}\Lume"; Filename: "{app}\LumeShell.exe"; WorkingDir: "{app}"; AppUserModelID: "{#RemakeAppId}"
Name: "{autodesktop}\Lume"; Filename: "{app}\LumeShell.exe"; WorkingDir: "{app}"; AppUserModelID: "{#RemakeAppId}"; Tasks: desktopicon

[Run]
Filename: "{app}\LumeShell.exe"; Description: "运行 {#RemakeName}"; Flags: postinstall nowait skipifsilent runasoriginaluser; Check: CanLaunchRemake
Filename: "{app}\LumeShell.exe"; WorkingDir: "{app}"; Flags: nowait skipifnotsilent runasoriginaluser; Check: IsRemakeUpdate

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  ProductUninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{8B29B016-65A4-4F35-8F0A-F6D7B9C10101}_is1';
  PreviewUninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{01A2757E-972E-7146-AC7B-B68E58940F0D}_is1';

#include "installer_shutdown_common.iss"
#include "installer_renamed_startup.iss"
#include "installer_notification_identity.iss"

function GetDriveTypeW(Root: String): Integer;
  external 'GetDriveTypeW@kernel32.dll stdcall';

type
  TStorageSecurity = record
    Length: DWORD;
    Descriptor: THandle;
    Inherit: LongBool;
  end;

function StorageAttributes(Path: String): Integer;
  external 'GetFileAttributesW@kernel32.dll stdcall';
function StorageDescriptor(Sddl: String; Revision: DWORD; var Descriptor: THandle; Size: THandle): Boolean;
  external 'ConvertStringSecurityDescriptorToSecurityDescriptorW@advapi32.dll stdcall';
function CreateStorage(Path: String; var Security: TStorageSecurity): Boolean;
  external 'CreateDirectoryW@kernel32.dll stdcall';
function ReleaseStorageDescriptor(Descriptor: THandle): THandle;
  external 'LocalFree@kernel32.dll stdcall';

function SafeStoragePath(const Path: String; var Missing: Boolean): Boolean;
var
  Current, Parent: String;
  Attributes, Error: Integer;
begin
  Result := False;
  Missing := False;
  Current := Path;
  repeat
    Attributes := StorageAttributes(Current);
    if Attributes = -1 then
    begin
      Error := DLLGetLastError;
      { Do not treat access denied or a blocked link as a missing folder. }
      if (Error <> 2) and (Error <> 3) then Exit;
      if Current = Path then Missing := True;
    end
    else if ((Attributes and FILE_ATTRIBUTE_DIRECTORY) = 0) or
            ((Attributes and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then Exit;
    Parent := ExtractFileDir(Current);
    if (Parent = '') or (Parent = Current) then Break;
    Current := Parent;
  until False;
  Result := True;
end;

const
  { Users: create subdirectories, traverse, read attributes and synchronize on
    this directory only. Each user's children are private to their creator,
    administrators and SYSTEM, even on a broadly writable installation drive. }
  StorageDacl = 'D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICIIO;FA;;;CO)(A;;0x1000A4;;;BU)';

procedure CreateStorageDirectory(const Name: String);
var
  Missing: Boolean;
  Path: String;
  Security: TStorageSecurity;
begin
  Path := ExpandConstant('{app}\') + Name;
  if not SafeStoragePath(Path, Missing) or not Missing then Exit;
  Security.Length := SizeOf(Security);
  Security.Inherit := False;
  if not StorageDescriptor(StorageDacl, 1, Security.Descriptor, 0) then
    RaiseException('无法准备 Lume 数据目录权限：' + Name);
  try
    { An existing directory is never opened for a permissions change. }
    if not CreateStorage(Path, Security) then
      Log('Could not create storage directory with private child permissions: ' + Name +
        ' (Windows error ' + IntToStr(DLLGetLastError) + ')');
  finally
    ReleaseStorageDescriptor(Security.Descriptor);
  end;
end;

function RegisteredDirectory(Root: Integer; const Key, Path: String): Boolean;
var
  Previous: String;
begin
  Result := RegQueryStringValue(Root, Key, 'Inno Setup: App Path', Previous) and
    (CompareText(RemoveBackslashUnlessRoot(Previous), RemoveBackslashUnlessRoot(Path)) = 0);
end;

function IsInstalledLume(const Path: String): Boolean;
begin
  Result := RegisteredDirectory(HKLM32, ProductUninstallKey, Path) or
    RegisteredDirectory(HKLM64, ProductUninstallKey, Path) or
    RegisteredDirectory(HKCU, ProductUninstallKey, Path) or
    RegisteredDirectory(HKCU, PreviewUninstallKey, Path);
end;

function CanUseInstallDir(const Path: String): Boolean;
var
  Entry: TFindRec;
begin
  Result := False;
  if (Length(Path) <= 3) or FileExists(Path) then Exit;
  if IsInstalledLume(Path) then
  begin
    Result := True;
    Exit;
  end;
  if not DirExists(Path) then
  begin
    Result := True;
    Exit;
  end;
  if not FindFirst(AddBackslash(Path) + '*', Entry) then Exit;
  try
    repeat
      { Uninstall deliberately keeps these two storage directories. A manual
        reinstall may reuse them, but never adopt another non-empty folder. }
      if (Entry.Name <> '.') and (Entry.Name <> '..') then
      begin
        if (CompareText(Entry.Name, 'Data') <> 0) and
           (CompareText(Entry.Name, 'Wallpapers') <> 0) then Exit;
        if ((Entry.Attributes and FILE_ATTRIBUTE_DIRECTORY) = 0) or
           ((Entry.Attributes and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then Exit;
      end;
    until not FindNext(Entry);
    Result := True;
  finally
    FindClose(Entry);
  end;
end;

function DefaultLumeDir(Param: String): String;
begin
  if GetDriveTypeW('D:\') = 3 then
  begin
    Result := 'D:\Lume';
    Exit;
  end;
  Result := ExpandConstant('{localappdata}\Programs\Lume');
end;

function IsOwnShortcut(const FileName: String): Boolean;
var
  Shell, Link: Variant;
  Target, Arguments, Preview: String;
begin
  Result := False;
  if not FileExists(FileName) then Exit;
  try
    Shell := CreateOleObject('WScript.Shell');
    Link := Shell.CreateShortcut(FileName);
    Target := Link.TargetPath;
    Arguments := Link.Arguments;
    if Arguments <> '' then Exit;
    Result := (CompareText(Target, ExpandConstant('{app}\LumeShell.exe')) = 0) or
      (CompareText(Target, ExpandConstant('{app}\LumeRemake.exe')) = 0);
    if not Result and RegQueryStringValue(HKCU, PreviewUninstallKey,
      'Inno Setup: App Path', Preview) then
      Result := CompareText(Target, AddBackslash(Preview) + 'LumeRemake.exe') = 0;
  except
    Log('Could not identify shortcut: ' + FileName);
  end;
end;

procedure RetireOldShortcuts(const Kind: String);
var
  Folder, Current, Old: String;
  Entry: TFindRec;
begin
  Folder := ExpandConstant('{user' + Kind + '}\');
  if Kind = 'desktop' then Current := ExpandConstant('{autodesktop}\Lume.lnk')
  else Current := ExpandConstant('{group}\Lume.lnk');
  if not IsOwnShortcut(Current) then Exit;
  if FindFirst(Folder + 'Lume*.lnk', Entry) then
  begin
    try
      repeat
        Old := Folder + Entry.Name;
        if (CompareText(Old, Current) <> 0) and IsOwnShortcut(Old) then DeleteFile(Old);
      until not FindNext(Entry);
    finally
      FindClose(Entry);
    end;
  end;
  Old := Folder + 'Lumedesktop.lnk';
  if IsOwnShortcut(Old) then DeleteFile(Old);
  Old := Folder + 'Lume 重制版.lnk';
  if IsOwnShortcut(Old) then DeleteFile(Old);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if not RemakeLaunchReady then Exit;
  if CurStep = ssDone then
  begin
    RetirePreviewUninstall;
    Exit;
  end;
  if CurStep <> ssPostInstall then Exit;
  UpdateRenamedStartup;
  RetireOldShortcuts('programs');
  if WizardIsTaskSelected('desktopicon') then RetireOldShortcuts('desktop');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Target, Previous: String;
  Upgrading, Missing: Boolean;
  ExitCode: Integer;
begin
  { /DIR and response files can bypass the directory page. Check before shutdown. }
  Target := RemoveBackslashUnlessRoot(ExpandConstant('{app}'));
  Upgrading := IsInstalledLume(Target);
  if not SafeStoragePath(AddBackslash(Target) + 'Data', Missing) or
     not SafeStoragePath(AddBackslash(Target) + 'Wallpapers', Missing) then
    Result := '无法安全访问安装目录下的 Data 或 Wallpapers。请检查目录权限，并确保路径不是链接。'
  else if not CanUseInstallDir(Target) then
    Result := '请选择空文件夹、已有 Lume 的安装目录，或仅保留 Data、Wallpapers 数据目录的原安装位置。'
  else if (ExpandConstant('{param:LUMEUPDATE|0}') = '1') and not Upgrading then
    Result := '未找到要更新的 Lume 安装，请重新打开 Lume 后重试。'
  else
  begin
    Result := PrepareLumeInstallation;
    { A manual move from the temporary preview folder must close its instance
      before the common single-instance identity opens the renamed program. }
    if (Result = '') and RegQueryStringValue(HKCU, PreviewUninstallKey,
      'Inno Setup: App Path', Previous) and
      (CompareText(Target, RemoveBackslashUnlessRoot(Previous)) <> 0) and
      FileExists(AddBackslash(Previous) + 'LumeRemake.exe') then
    begin
      if (not Exec(ExpandConstant('{tmp}\LumeSetupShutdown.exe'),
        '--directory "' + AddBackslash(Previous) + '."',
        ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ExitCode)) or
        ((ExitCode <> 0) and (ExitCode <> 10)) then
        Result := '请退出正在运行的 Lume 后重试，原有配置和登录数据将保留。';
    end;
  end;
end;

procedure RemoveOwnedLogonTask(const ProductName, Executable: String);
var
  Scheduler, Root, Task, Definition, Actions, ExecAction: Variant;
  TaskName, TaskPath, Arguments: String;
begin
  TaskName := ProductName + ' Startup (' + GetUserNameString + ')';
  try
    Scheduler := CreateOleObject('Schedule.Service');
    Scheduler.Connect();
    Root := Scheduler.GetFolder('\');
    Task := Root.GetTask(TaskName);
    Definition := Task.Definition;
    Actions := Definition.Actions;
    if Actions.Count <> 1 then Exit;
    ExecAction := Actions.Item(1);
    TaskPath := ExecAction.Path;
    Arguments := ExecAction.Arguments;
    if (CompareText(TaskPath, Executable) = 0) and (Arguments = '--tray-only') then
      Root.DeleteTask(TaskName, 0);
  except
    Log('Lumedesktop logon task absent or unavailable. ' + GetExceptionMessage);
  end;
end;

procedure RemoveOwnedStartup(const ProductName, Executable: String);
var
  RunCommand: String;
begin
  if RegQueryStringValue(HKCU64, RunKey, ProductName, RunCommand) and
     (CompareText(RunCommand, '"' + Executable + '" --tray-only') = 0) then
    RegDeleteValue(HKCU64, RunKey, ProductName);
  if RegQueryStringValue(HKCU32, RunKey, ProductName, RunCommand) and
     (CompareText(RunCommand, '"' + Executable + '" --tray-only') = 0) then
    RegDeleteValue(HKCU32, RunKey, ProductName);
  { StartupApproved records contain the user's Windows choice. Preserve them. }
  RemoveOwnedLogonTask(ProductName, Executable);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Executable: String;
  ResultCode: Integer;
begin
  if CurUninstallStep <> usUninstall then Exit;
  if (not Exec(ExpandConstant('{app}\LumeSetupShutdown.exe'),
    '--directory "' + ExpandConstant('{app}\.') + '"',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ResultCode)) or
    ((ResultCode <> 0) and (ResultCode <> 10)) then
    RaiseException('无法关闭 Lume，请退出后重新卸载。');
  RemoveInstalledNotificationIdentity;
  Executable := ExpandConstant('{app}\LumeShell.exe');
  RemoveOwnedStartup('Lume', Executable);
  RemoveOwnedStartup('Lumedesktop', Executable);
  { An incomplete preview rename can retain its former filename. }
  Executable := ExpandConstant('{app}\LumeRemake.exe');
  RemoveOwnedStartup('Lume', Executable);
  RemoveOwnedStartup('Lumedesktop', Executable);
end;
