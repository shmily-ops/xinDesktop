# 在 Windows 上构建 Lume 1.2.0

## 环境

- Windows x64；Visual Studio 2022 或 Build Tools 2022，选择“使用 C++ 的桌面开发”，包括 MSVC v143 x64/x86、Windows SDK（含 C++/WinRT）和 C++ CMake 工具。建议 MSVC 14.44、Windows SDK 10.0.26100。
- CMake 3.25 或更新版本、Ninja、PowerShell 7（`pwsh.exe`）、Node.js 22 或更新版本。Node 仅用于校验任务栏依赖，不需要 npm 安装依赖。
- 制作安装器另需 Inno Setup 6（`ISCC.exe`）、支持该安装包的 innounp（已测试 2.67.9）。可通过 `PATH`、`-Iscc` 和 `-InnoUnp` 指定。

请把 ZIP 完整解压到可写的本地目录，例如 `D:\src\Lume`。从源码根目录运行以下命令，不需要 Git 历史、本机开发脚本或开发者的证书。建议避免过深的目录，以免触发 Windows 工具链路径限制。

## 编译客户端

```powershell
.\Build.cmd
```

脚本通过 `vswhere` 加载 x64 MSVC 环境，使用 `native-rebuild` 下的 `settings-shell` 预设。输出为 `build-artifacts\native-rebuild\settings-shell\IceShell.exe`。此步骤不需要下载安装器；只编译时缺少独立分发的任务栏组件、动态壁纸播放器和部分字体。可设置环境变量 `CMAKE_BUILD_PARALLEL_LEVEL` 限制编译并行度。

## 生成安装包

在 [1.2.0 发布页](https://github.com/HloongDev/Lumedesktop/releases/tag/v1.2.0) 下载 `LumeSetup-1.2.0.exe`（仅作为上游运行时输入）。任选一种方式：

```powershell
.\Build.cmd -Installer "D:\Downloads\LumeSetup-1.2.0.exe"
.\Build.cmd -AppDir "D:\Apps\Lume"
```

第一种方式校验安装包的 SHA-256 后按文件名提取所需依赖，不运行安装器。第二种方式从现有 1.2.0 安装目录读取同一组依赖。路径必须指向含 `taskbar-runtime`、`wallpaper-runtime` 和 `ui` 的目录。若找不到工具，可运行：

```powershell
.\Build.cmd -Installer "D:\Downloads\LumeSetup-1.2.0.exe" -Iscc "D:\Tools\Inno Setup 6\ISCC.exe" -InnoUnp "D:\Tools\innounp.exe"
```

`Prepare-Runtime.ps1` 校验并准备 `mpv.exe`、`d3dcompiler_43.dll` 和 6 个时钟字体。`Prepare-Taskbar.ps1` 校验并准备含 x64、ARM64、运行库、框架及许可的 38 项任务栏依赖。对应的 TranslucentTB 源码版本和修改见 [SOURCE.md](native-rebuild/vendor/taskbar-runtime/2026.1/SOURCE.md)。外部文件的使用条款见 [THIRD-PARTY.md](THIRD-PARTY.md)。

其余文件从本仓库编译或按清单复制。安装包输出到 `build-artifacts\native-rebuild\package-remake\<时间戳>\IceSetup-1.2.0.exe`。打包脚本解包校验文件数量、每项 SHA-256、版本、安装目录规则和播放器启动。查看同目录的 `verification.json`、`build.log`、`compile.log` 和 `extract.log`。这些本地文件可能包含你的目录名，请勿原样公开。

## 与签名发行版的区别

`SOURCE-REVISION.txt` 标记客户端基线和正式安装包摘要。公开版保留客户端实现及安装器逻辑，调整了路径、字符集、依赖获取方式和来源说明中的本机路径。默认本地打包不签名，包含 97 个应用文件；正式版的 110 个文件另含 10 个通知身份文件和 3 个外部图标。自编译版不自动注册已签名的 Windows 通知身份，依赖它的通知功能可能受限。

签名、通知身份清单、编译路径和时间戳会影响二进制内容。正式安装包的哈希只用于核对输入，不应拿它检查自编译安装器。打包不会启动安装或修改已有安装。自行运行安装器会使用与正式版相同的应用标识，建议在独立测试系统中验证安装和升级。
