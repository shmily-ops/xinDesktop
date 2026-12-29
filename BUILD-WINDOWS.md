# Lume Local（v0.1-dev7）Windows 编译指南

源码包：`lume-win11-v0.1-dev7-source.zip`（解压后目录为 `lume-local/`，含 1239 个文件，已去掉 showcase 演示素材）

## 一、你需要准备的环境（按需二选一）

### 方案 A：本机安装编译环境（一次性）

1. Visual Studio 2022 或 [Build Tools 2022](https://visualstudio.microsoft.com/downloads/)（免费）
   - 勾选工作负载：**使用 C++ 的桌面开发**
   - 组件确认：MSVC v143 x64/x86、Windows 11 SDK（建议 10.0.26100，含 C++/WinRT）、CMake、Ninja
2. PowerShell 7（`pwsh`）：https://github.com/PowerShell/PowerShell/releases
3. Node.js 22+（仅用于校验任务栏依赖，不装也能编译主程序）

### 方案 B：GitHub Actions 云端编译（不用装任何东西）

1. 在 GitHub 建一个**私有空仓库**
2. 把解压后的 `lume-local/` 内容全部推上去（包含 `.github/workflows/windows-build.yml`）
3. 仓库页面 → Actions → 选择 "Windows 11 x64 client" → Run workflow
4. 约 20–40 分钟后在该次运行页面底部下载 artifact

## 二、本机编译步骤（方案 A）

解压到较浅路径（如 `D:\src\lume-local`，避免 Windows 路径长度限制），然后 PowerShell 7 中：

```powershell
cd D:\src\lume-local
.\Build.cmd
```

成功后输出位置：

```text
build-artifacts\native-rebuild\settings-shell\
└── LumeShell.exe        ← 主程序
```

注意：`Build.cmd` 内部会调用 vswhere 自动找 MSVC，无需手动开开发者命令行。

### 只编译不打包（首次推荐）

`Build.cmd` 不带参数就是纯编译，不需要下载安装器，也不需要 Inno Setup。

### 完整安装包（可选，后续再说）

需要官方 LumeSetup-1.2.0.exe 提取运行时依赖：

```powershell
.\Build.cmd -Installer "D:\Downloads\LumeSetup-1.2.0.exe"
```

涉及 38 个任务栏运行时文件、mpv 播放器、字体，缺一个都会打包失败，第一次先跳过。

## 三、编译完成后先跑测试

```powershell
cd D:\src\lume-local\native-rebuild
ctest --preset settings-shell -R "local|idle|visibility|wallpaper"
```

这一步会运行本地新增的回归：壁纸遮挡策略、图标缓存、弹簧动画、锁屏恢复。失败信息会直接打印原因。

## 四、性能对照测试（核心步骤）

### 第 1 步：先装原版，建立基线

从 GitHub Releases 装 Lume 1.2.0 官方版，正常使用配置好你的 Dock/壁纸/灵动岛。

### 第 2 步：原版采样

```powershell
# 静止桌面 120 秒
.\Measure-Desktop.ps1 -Build original -Scenario idle
# 全屏游戏 120 秒（先启动游戏再等待脚本 5 秒倒计时结束）
.\Measure-Desktop.ps1 -Build original -Scenario fullscreen
# GPU 采集
.\Measure-Desktop.ps1 -Build original -Scenario all -IncludeGpu
```

### 第 3 步：跑我们的版本，同样采样

用编译出的 `LumeShell.exe`（需按第二节方式补齐运行时依赖，或直接把 build 目录当作便携目录运行），重复相同场景：

```powershell
.\Measure-Desktop.ps1 -Build local -Scenario idle
.\Measure-Desktop.ps1 -Build local -Scenario fullscreen
.\Measure-Desktop.ps1 -Build local -Scenario all -IncludeGpu
```

### 第 4 步：对比结果

输出在 `%LOCALAPPDATA%\LumeLocal\Measurements\`，每场景两份文件：

- `*-summary-*.csv`：CPU 平均/P95/P99、内存峰值、句柄、DWM 开销 —— **直接对比这份**
- `*-yyyyMMdd-*.csv`：逐秒明细 + 玻璃帧分布（`frame_ms_buckets` 列，le33 之后的桶非零就是掉帧证据）

### 内置秒级采样（可选）

运行我们的 LumeShell.exe，打开设置窗口后按 **Ctrl+Shift+F9**，30 秒后自动生成 `%LOCALAPPDATA%\LumeRemake\Settings\render-*.csv`，含玻璃实例逐秒 frames/checks/idle 计数。

## 五、常见问题

| 现象 | 处理 |
|---|---|
| `Missing cl.exe / cmake.exe / ninja.exe / pwsh` | Build.cmd 报的，回第一节补装 Build Tools 组件 |
| LumeGlass.dll 相关报错 | 确认 Windows SDK 含 C++/WinRT（勾了桌面 C++ 工作负载就有） |
| LumeShell.exe 启动缺 mpv/字体 | 正常，`Build.cmd` 纯编译不含外部运行时；核心 UI/Dock/灵动岛可先测 |
| 路径过长报错 | 把源码放 `D:\src\lume-local` 这类短路径 |
| 测试里 `lume-mpv-process-controller-test` 失败 | 壁纸播放类测试依赖运行时，先跑 `-R "local|visibility|idle"` 这批 |

## 六、这版源码相对原版的改动范围

- 已移除：账号/会员/商城/在线更新/在线壁纸目录/在线歌词/网易云封面补全/顶部菜单栏/鼠标美化
- 已恢复：桌面图标收纳（「图标美化」页的双击隐藏 / 完全隐藏 / 空闲自动隐藏）。默认不启用，需在该页打开「启用图标隐藏」才会安装全局输入钩子，避免影响全屏游戏的光标路径
- 已优化：壁纸遮挡精确矩形判定、多屏共享一次窗口枚举、锁屏 2s 兜底轮询、壁纸页画刷复用、视频帧免重传、图标缓存去重、静止弹簧跳过
- 已保留：全部玻璃 Shader、动画时钟、144Hz VBlank、MPV 硬解参数、最小化动画 —— **画质相关零改动**
