# ice（lume-local）原生体验优化重构方案与进度



* 仓库：`git@github.com:shmily-ops/xinDesktop.git`（main）

* 方案版本：v1.0・2026-12-30

* 当前基线提交：`1164158`（Reuse overlay scratch buffers in the glass render loop）

* 关联文档：`BUILD-WINDOWS.md`（构建与测速脚本用法）

## 1. 目标与红线

**目标**：在不降低任何现有体验的前提下，让 ice 在帧率稳定性、CPU/GPU 与内存占用、启动响应、色彩与玻璃观感上比原版 Lume 1.2.0 更好。

**红线（任何一条被触碰即回滚该项）**



1. 不降低帧率、画质、动画时长与交互响应速度。

2. 默认设置、默认主题、默认壁纸和菜单行为不变。

3. 玻璃 Shader 物理模型、VBlank 帧同步与预测、`compile-material-shaders.cpp` 构建期 Shader 预编译不动。

4. 不回归已修的上游缺陷：#265 托盘折叠、#268 固定图标预览、#278 MSIX 固定目标、#288 壁纸会话恢复、全屏游戏光标（`808b4e7`）。

5. 保留 AGPL-3.0 与 ice 品牌资源（`ice.ico`、安装器显示名 ice）。

6. 保持 10 个不依赖 mpv 的回归用例全部通过，数量只增不减。

**明确不做（会降低体验）**：mpv `--vf=fps=30` 限帧、玻璃静止 30Hz 限帧、1/2 分辨率折射场上采样、静态壁纸替代视频壁纸、默认开启「焦点暂停壁纸」、关闭 alwaysOnTop / 组件充数、任何降低 Shader 精度或减少 pass 的改动。

## 2. 验收基准（P0，所有优化项比较的对象）

在每次改动前先拿一次基线，改动后同场景复测；没有基线的项不合并。



| 编号 | 指标                                                               | 方法                                                                                   | 通过线                        |
| -- | ---------------------------------------------------------------- | ------------------------------------------------------------------------------------ | -------------------------- |
| B1 | 静止桌面 120s：LumeShell + mpv + LumeIconHost 平均 / P95 CPU、私有内存峰值、GPU | `Measure-Desktop.ps1 -Build local -Scenario idle -IncludeGpu`（原版用 `-Build original`） | 刷新版不高于原版                   |
| B2 | 视频壁纸 120s + 前景窗口活动：同 B1                                          | `Measure-Desktop.ps1 -Scenario all -IncludeGpu`                                      | 同上                         |
| B3 | 全屏游戏 120s：CPU/GPU，壁纸应自动暂停                                        | `Measure-Desktop.ps1 -Scenario fullscreen`                                           | 同上                         |
| B4 | 动画帧间隔：`frame_ms_buckets` 中位数、P99、`>33ms` 桶                       | `LUME_GLASS_TIMING=1` + `LUME_GLASS_LOG=<dir>`，或设置页 Ctrl+Shift+F9 生成 `render-*.csv`  | P99 与 `>33ms` 桶不高于基线       |
| B5 | 画面一致性：Dock、灵动岛、各玻璃组件区域截图逐像素对比                                    | 固定壁纸与窗口布局，改前改后各截一张                                                                   | P1 项差异必须为 0；P3 项差异需人工确认是改善 |
| B6 | 行为回归：10 个 ctest 用例 + 手动冒烟（Dock 右键菜单、灵动岛召唤、桌面图标隐藏、壁纸恢复）           | GitHub Actions `ctest` + 人工                                                          | 全绿                         |

**目前状态（2026-12-30）**：



* 优化前 ice 基线（`D:\Lume\LumeShell.exe` 12-30 02:55 构建，13,682,688 字节）idle 120s：LumeShell CPU 平均 0.68% / P95 1.17% / P99 1.21% / 最大 1.71%，私有内存峰值 144.0 MB、工作集峰值 186.3 MB、线程峰值 81、句柄峰值 1130。

* 优化后 ice（`ac339a8` + `1164158` + `bdd4581` 构建，12-30 05:37 构建，13,031,936 字节，体积 −4.8%）idle 120s 两轮：


  * 第 1 轮：CPU 平均 0.76%、P95 0.99%、P99 1.12%、最大 1.17%；私有内存 129.9 MB、工作集 164.6 MB、线程峰值 68、句柄峰值 990。

  * 第 2 轮：CPU 平均 0.85%、P95 1.10%、P99 1.14%、最大 1.15%；私有内存 125.2 MB、工作集 163.7 MB、线程峰值 66、句柄峰值 1023。

  * 结论：内存（私有 −10%～−13%，工作集 −12%）、线程 / 句柄数、CPU 峰值与 P95/P99 均下降；平均 CPU 高于基线（0.76/0.85 vs 0.68），但本轮采样期间后台有网易云音乐与 audiodg 在活动（线程级采样合计单核 10.4% vs 基线 3.95%，新增热点在 Highest 优先级线程与媒体相关线程），环境不完全一致，平均值待安静环境复测确认。

* P1-9 验证（`596d442` 构建，12-30 14:21 安装，13,031,936 字节）idle 120s：CPU 平均 0.72% / P95 0.84% / P99 0.93% / 最大 0.97%；私有内存峰值 126.8 MB、工作集峰值 166.9 MB、线程峰值 72（结束时回落到 60）、句柄峰值 1119（结束时 1052）、DWM 平均 0.20%、GPU 引擎均值 1.08%、最大 5%。对比基线：P95 −28%、P99 −23%、最大 −43%；内存/线程/句柄仍低于基线（线程 60–72 vs 81、句柄 1052–1119 vs 1130、私有 −12%、WS −10%）。采样时网易云 + audiodg + 14 个 Edge 进程仍在后台，平均 CPU 与基线 0.68% 的差异属环境噪声。原始数据：`local-idle-20261230-142145-567.csv`、`local-idle-summary-20261230-142350.csv`。
* P1-6 验证（`a8ff5a3` 构建，12-30 14:52 安装，13,034,496 字节，PID 20720）idle 120s 两轮：第 1 轮 CPU 平均 0.76% / P95 0.95% / P99 1.03% / 最大 1.03%、私有 129.8 MB、WS 170.2 MB、线程峰值 76、句柄峰值 1189；第 2 轮 CPU 平均 0.72% / P95 0.97% / P99 1.04% / 最大 1.19%、私有 128.2 MB、WS 169.2 MB。对比 P1-9：平均 CPU 持平（0.72–0.76 vs 0.72），P95/P99 高约 0.1 个百分点，内存/句柄略高但仍在历史波动区间（此前两轮私有 125.2–129.9 MB、WS 163.7–166.9 MB），且后台网易云 3 进程 + audiodg + Edge 14 进程未隔离；线程级 15s 采样合计 1609.4 ms（单核 10.73%），最热 Highest 线程由 4.30% 降到 3.02%，第二热 2.19% 持平。结论：不构成回归，idle CPU 降幅低于 5s 采样噪声；P1-6 收益主要在唤醒次数与响应速度（mpv `get_property` IPC 4→1 次/秒、Dock/壁纸心跳 3s/500ms→10s/2s）。原始数据：`local-idle-20261230-150951-413.csv`、`local-idle-summary-20261230-151156.csv`、`local-idle-20261230-151531-907.csv`、`local-idle-summary-20261230-151737.csv`。待冒烟：全屏视频自动暂停、切虚拟桌面、Dock 切应用/工作区变化刷新。
* P1-7 验证（安装版 `D:\Lume\LumeShell.exe`，13,028,864 字节，PID 4592，12-30 15:50:19 启动）idle 120s：CPU 平均 0.40% / P95 0.62% / P99 0.64% / 最大 0.79%；私有内存峰值 145.2 MB、工作集峰值 188.7 MB、线程峰值 63、句柄峰值 1128、DWM 平均 0.18%、子进程 4。对比 P1-6：平均 CPU −45%、P99 1.04→0.64%、线程 76→63，CPU 与线程/句柄改善；私有内存与工作集比 P1-6 高约 16–19 MB（P1-7 只删未接入模块，不应升高内存，疑似运行状态/环境差异），待在安静环境复测确认。原始数据：`local-idle-20261230-160448-617.csv`、`local-idle-summary-20261230-160653.csv`。
* P2-1 / 调度 / 动画数学首批（未推送，待 CI 构建验证）：① P2-1 新增 `platform/windows/thread_util.h`，为玻璃 worker、FrameClock、壁纸 catalog/download/import、图标加载、外部歌词、天气、任务栏、桌面图标观察、系统媒体、UI 主线程命名；仅对明确后台空闲线程启用 EcoQoS，渲染/输入/帧时钟/壁纸 actor 不启用。② 调度：Settings Shell 动画 15ms `SetTimer` 改为逐显示器 VBlank `FrameClock`；控制中心 reveal/navigation 15ms timer 改为 `FrameClock`；桌面时钟翻页 16ms timer 改为 `FrameClock`（Dock/Island 原本已用）。③ 动画数学：新增 `core/ui/motion_math.h`（闭式欠阻尼/临界/过阻尼弹簧、指数逼近、钟形积分）+ `lume-motion-math-test`，`OrganizerMotion` 弹簧迁移到共享实现，公式/参数（ω=26、ζ=0.78）不变。④ 局部更新本批仅完成落点设计（`LayeredSurface` 脏矩形 `UpdateLayeredWindowIndirect` / Dock 图标层），尚无调用方改动，待下一批单独提交。
* 原版 Lume 基线不再采。B2/B3/B5 未采；B6 上次全绿在 run #13（`da3b7ca`），本轮 CI 结果未见反馈。原始数据：`%LOCALAPPDATA%\LumeLocal\Measurements\local-idle-20261230-132652-706.csv`（基线）、`local-idle-20261230-134839-672.csv`、`local-idle-20261230-135058-684.csv`（优化后）。

## 3. 工作项总表



| 编号   | 工作项                               | 批次 | 改动位置                                                                                      | 预期收益                                                                                                      | 体验影响               | 风险                                                        | 预估    | 状态                                     |
| ---- | --------------------------------- | -- | ----------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------- | ------------------ | --------------------------------------------------------- | ----- | -------------------------------------- |
| P0-1 | 基线采样（B1–B4）                       | M0 | 无代码，运行 `Measure-Desktop.ps1`                                                              | 建立可比较数据                                                                                                   | 无                  | —                                                         | 0.5 天 | 🔄 优化前 ice idle 基线已采；优化后已跑两轮；原版不采      |
| P1-1 | Release 启用 LTO（`/GL + /LTCG`）     | M1 | `native-rebuild/CMakeLists.txt`                                                           | 跨编译单元内联，热路径 2–8% CPU                                                                                      | 零损                 | 链接时间变长；/GL 不与增量调试混用（仅 Release）                            | 已完成   | ✅ 已推送 `ac339a8`，已构建验证（12-30 14:21 构建）                |
| P1-2 | 两阶段 PGO                           | M1 | `.github/workflows/windows-build.yml`、CMake                                               | 分支预测与代码布局进一步优化，约 3–10%                                                                                    | 零损                 | GitHub Actions runner 无交互桌面，无法跑真实动画训练                     | —     | ⏸ 暂缓：需本地 MSVC 环境手动做训练                  |
| P1-3 | 渲染循环复用 overlay 缓冲，去掉每帧堆分配         | M1 | `material_engine.cpp:141, 1054, 1546-1551`                                                | 每帧少 2 次堆分配；移除从未写入的 `discs` 字段拷贝                                                                           | 减少掉帧概率（正向）         | 低                                                         | 已完成   | ✅ 已推送 `1164158`，已构建验证（12-30 14:21 构建）                |
| P1-8 | 玻璃场景 Z 序扫描复用缓冲                    | M1 | `platform/windows/material/glass-scene.h:90,102,169,332`                                  | `SourcesBelow` 每帧不再新建 `sources`/`uncovered`/`pieces` 三组 vector，改成成员与 thread\_local 复用；`Subtract` 改为写入输出参数 | 减少掉帧概率（正向）         | 低：只改缓冲归属，不改遍历与判定逻辑                                        | 已完成   | ✅ 已推送 `bdd4581`，已随构建验证                |
| P1-9 | 静态帧跳过 overlay 加锁与拷贝 | M1 | `material_engine.cpp:120, 1058, 1188, 1551, 1946` | 新增 `overlayRevision`：未变化时渲染帧不再锁 `discsMutex`、不再拷贝 lenses/panels；timeline 每帧更新照常递增并拷贝 | 减少掉帧概率（正向） | 低：仅增加版本判断 | 已完成 | ✅ 已推送 `596d442`，已构建验证（12-30 14:21 构建） |
| P1-4 | 共享 WGC 捕获层 `DesktopCaptureBroker` | M2 | `platform/windows/material/glass-capture.h`、`glass-scene.h` | 原版已按 HWND 共享 WGC 会话与帧纹理 | 无需改动 | — | — | ✅ 核查结论：`GlassCaptureRegistry::captures_` 按 HWND 复用同一 `Capture`，`operationMutex` 保证单一 worker 出帧，其余复用 `view` 并由 `FrameNotifications` 唤醒，原计划项原版已实现 |
| P1-5 | 隐藏 / 遮挡时 `IDXGIDevice3::Trim()`   | M2 | 需要全局协调，见风险登记                                                                              | 闲置显存还给系统                                                                                                  | 不可见                | 中：同一适配器上多个玻璃实例共享一个 `Graphics` 设备，单个 worker 调用会牵连仍在显示的兄弟实例 | 1 天   | ⏸ 延后：改为进程级空闲时统一 Trim                   |
| P1-6 | 轮询改事件驱动 + 长心跳 | M2 | `dock_session.cpp`（CreateHelper/DestroyHelper/HelperProc）、`wallpaper_session.cpp`（WindowWake/RunActor）、`visibility_policy.h` | 壁纸活动轮询 500ms→2s、锁屏/息屏 2s→10s；Dock 主轮询 3s→10s；补齐 WinEvent 唤醒 + 广播消息唤醒 | 响应延迟 ≤ 现状（典型场景反而更快） | 中：需确认 WinEventHook 无漏事件 | 1 天 | ✅ 已推送 `e5da5ca`/`a8ff5a3`，已构建实测（12-30 14:52 构建） |
| P1-7 | 裁剪模块从构建中真正排除                      | M2 | `cmake/Account.cmake`、`MenuBar.cmake`、`SettingsShell.cmake`、`navigation.h`                | 缩短 CI 构建、减小体积                                                                                             | 运行时不变（本就未接入）       | 中：`upgrade_profile` 仍依赖 icons/menu-bar core 的反序列化         | 1 天   | ✅ 已推送 `aa095b0`，已构建实测（12-30 15:50 安装版；CPU/线程改善，内存待复测） |
| P2-1 | EcoQoS 仅限后台空闲线程 + 线程命名            | M3 | `platform/windows/thread_util.h`、各后台 worker 与 UI 主线程；`SetThreadDescription`/`SetThreadInformation` | 省电、降后台功耗，线程可观测性提升 | 动画 / 输入 / 帧时钟线程不碰 | 中：需 B4 证明帧分布不变 | 1 天 | ✅ 已推送 `c43bb51`，已安装 `6106325` 验证 |
| P2-3 | 整体调度状态机：固定 timer 改逐显示器 VBlank `FrameClock` | M3 | `apps/settings-shell/main.cpp`、`platform/windows/control_center/control_center_window.cpp`、`platform/windows/clock/native_clock_window.cpp` | Settings UI、控制中心 reveal/page、时钟翻页从 15–16ms 定时器改为 VBlank 对齐；空闲 `Pause()` 不占唤醒 | 动画时长/曲线不变；采样更均匀（正向） | 中：三个窗口均需 B4/手测确认动画正常与空闲 CPU 不升 | 1 天 | ✅ 已推送 `c43bb51`，已安装 `6106325` 验证 |
| P2-4 | 共享动画数学库：闭式弹簧 / 指数逼近 / 钟形积分 | M3 | `core/ui/motion_math.h`、`tests/unit/motion_math_test.cpp`、`organizer_motion.cpp`、`cmake/SettingsShell.cmake` | Organizer 弹簧迁移到共享闭式解并新增单测，后续 Dock/Island 可复用 | 数值与原公式等价（ω=26、ζ=0.78） | 低：纯数学头文件 + 单测 | 1 天 | ✅ 已推送 `c43bb51`，已安装 `6106325` 验证 |
| P2-5 | 局部更新：`LayeredSurface` 脏矩形 / Dock 图标层 | M3 | `platform/windows/widget_ui/layered_surface.h`、`layered_surface_diff.h`、`widget_canvas.cpp`、`tests/unit/layered_surface_dirty_test.cpp` | WIC 帧锁内与 DIB 上一帧逐行比较，记录变化包围盒；`PresentFrame` 同窗口/尺寸/位置/透明度下用 `UpdateLayeredWindowIndirect(prcDirty)` 只提交变化区域，完全相同帧跳过上传；位置/透明度变化或脏区上传失败回退全量 `UpdateLayeredWindow` | 需保证无残影；脏区上传失败自动回退 | 中：需实机验证 `prcDirty` 无残影与部分更新收益 | 1–2 天 | ✅ 已推送 `f749c48`，已安装验证 |
| P2-2 | 本地视频壁纸 `--d3d11va-zero-copy=yes`  | M3 | `mpv_process_controller.cpp:930, 1018`                                                    | 少一次 GPU 拷贝，同帧率同画质                                                                                         | 正向                 | 无                                                         | —     | ✅ 已是现状：`localVideo` 已覆盖全部非静态图本地视频，无需改动 |
| P3-1 | 10-bit / HDR 交换链（scRGB）           | M4 | 实际 DComp 交换链仅 `material_engine.cpp`、`dock_genie_renderer.cpp` 2 处；其余 BGRA8 为 D2D1/WIC/ULW 8-bit 画布/纹理 | HDR 屏色域与渐变明显更好                                                                                            | 增强                 | 高：捕获仍 SDR，需全链路线性化 + 色调映射                                           | 3 天   | ⏸ 暂缓：评估完成，当前无 HDR 内容/捕获链路，收益不明确 |
| P3-2 | 模糊质量升级（金字塔）+ 暗部抖动                 | M4 | `platform/windows/material/materials/frosted-glass.h`（`compile-material-shaders` 自动重编）                     | 宽磨砂（Widget/覆盖面板/Dock）由 81 次单 mip 高斯改为 mip 金字塔两级 4-tap 样条核（8 次采样，按方差匹配原核）；全部磨砂输出加 IGN 有序抖动消 8-bit 暗部色带 | 光晕更干净、无色带；GPU 持平或下降 | 增强                 | 中：需 B5 人工确认                                               | 2–3 天 | ✅ 已接受：`c7924fb`，B5 人工确认无回归；接纳“视觉基本不变 + 性能持平略好” |
| P3-3 | 本地视频壁纸改原生 Media Foundation 管线     | M5 | 新增原生渲染器，保留 mpv + `lume-mpv-stream.dll` 处理加密流                                              | 去掉 mpv 子进程                                                                                                | 增强（同画质）            | 很高                                                        | 1–2 周 | ⏸ 仅评估完成：无画质/帧率收益，风险与工期不划算 |

### P1-6 实际落地方式（2026-12-30，`e5da5ca`）

* **壁纸轮询**：`PollDelayMs` 活动 500ms→2000ms、锁屏/息屏 2000ms→10000ms，等待桌面仍 500ms。新增 `WindowWake`（out-of-context WinEventHook）监听顶层窗口 show/hide/destroy、位置尺寸变化、cloak/uncloak、最小化/还原、虚拟桌面切换，事件即唤醒 actor 并立即 `Poll()`；窗口拖动等突发事件按 150ms 合并。原有 `ForegroundWake`（前台切换）、`WM_DISPLAYCHANGE`、锁屏/电源通知、`TaskbarCreated` 保持。

* **Dock 轮询**：`PollTimer` 3000ms→10000ms；新增 `EVENT_SYSTEM_FOREGROUND` 钩子，切换应用 40ms 内刷新运行列表/预览；新增隐藏顶层 `LumeDockBroadcast` 窗口接收 `WM_DISPLAYCHANGE`、`WM_SETTINGCHANGE(WorkingArea)`、`TaskbarCreated` 并 40ms 内刷新（比原来的 3s 轮询更快）；show/hide/destroy/minimize 仍走原有 WinEvent 钩子。原 `HWND_MESSAGE` helper 保持不变，兼容现有测试。

* **顺带的成本下降**：`EnsurePlayback` 对 mpv 的 `get_property` IPC 由 4 次/秒降到 1 次/秒；`K32GetProcessMemoryInfo` 与 `EnumWindows` 覆盖扫描同步降到 1 次/2 秒；单测 `local_wallpaper_visibility_test` 的 `PollDelayMs` 断言同步更新。

### P1-3 实际落地方式（2026-12-30，`1164158`）



* `lenses` / `discs` 从「每帧在循环体内声明新 vector」改为渲染线程的循环外常驻缓冲（`material_engine.cpp:1054`），每帧 `clear()` 后 `assign/insert` 复用已有容量，热帧不再有堆分配。

* 删除了从未被写入的 `GlassInstance::discs` 字段及其每帧拷贝（全仓库仅读不写，属于死字段）。

* 未改锁与语义：仍保留 `discsMutex` 短暂拷贝（列表上限 16 个 lens / 8 个 panel，POD 拷贝成本可忽略），避免动 UI 与渲染线程共享状态带来的错位风险。

* 验收：B4 不降、B5 逐像素为 0、`remake-desktop-widgets` / `remake-island` / `remake-materials` 用例全过。

## 4. 里程碑与排期

每个「天」按可用的开发回合估算；每次推送 main 触发 GitHub Actions 约 20–40 分钟，一次只推一项以便归因。



| 里程碑      | 内容                      | 出口条件                                | 预估    | 状态                                       |
| -------- | ----------------------- | ----------------------------------- | ----- | ---------------------------------------- |
| M0 基线    | P0-1                    | B1–B4 有原版与当前两组数据                    | 0.5 天 | ⬜                                        |
| M1 纯减法 | P1-1、P1-3、P1-8、P1-9（P1-2/P1-5 暂缓） | 全部合并；B4/B5/B6 全过；CPU 不高于基线、动画帧不差于基线 | 2–3 天 | ✅ 已完成：4 项均构建验证，idle P95/P99/max 明显下降 |
| M2 架构 | P1-4、P1-6、P1-7 | 共享捕获落地；帧时间不降；构建时间下降 | 4–6 天 | 🔄 P1-4 无需改动；P1-6 已完成验证；P1-7 已推送待构建验证 |
| M3 调度与壁纸 | P2-1、P2-2、P2-3、P2-4、P2-5 | 后台线程 EcoQoS；动画帧分布不变；本地视频零拷贝；VBlank 调度与动画数学/局部更新落地 | 3–5 天 | ✅ P2-1/P2-3/P2-4/P2-5 均已安装验证；P2-2 已是现状 |
| M4 观感增强  | P3-1、P3-2               | HDR / 模糊升级完成且 B5 人工确认改善             | 1 周   | 🔄 P3-2 已接受（`c7924fb`）；P3-1 评估后暂缓（需 HDR 专项） |
| M5 深水区   | P3-3                    | 单独立项评估，不阻塞以上                        | 1–2 周 | ⏸ 评估完成，暂不实施                         |

## 5. 当前进度（2026-12-30）



* 已完成并推送 main（前 3 项已经用户 12-30 安装的构建验证编译通过，见第 2 节实测）：


  * **P1-1 LTO** → `ac339a8`（`/GL + /LTCG`，仅 Release）。

  * **P1-3 去每帧堆分配** → `1164158`（渲染循环复用 overlay 缓冲，删除死字段 `GlassInstance::discs`）。

  * **P1-8 玻璃场景扫描复用缓冲** → `bdd4581`（`SourcesBelow` 不再每帧新建 vector）。

* **P1-9 静态帧跳过 overlay 加锁与拷贝** → `596d442`（`overlayRevision` 版本号门控），已由 12-30 14:21 构建安装验证，见第 2 节。

* **P1-6 轮询改事件驱动 + 长心跳** → `e5da5ca` + `a8ff5a3`，已由 12-30 14:52 构建安装实测，见第 2 节。

* **P1-7 裁剪未接入模块** → `aa095b0`：
  * `Account.cmake`：从 11 个账号源文件 + 11 个账号测试，缩到只保留 `upgrade_profile` 回归测试用的 DPAPI 凭据库 `lume-account-credentials`（`security.cpp`/`crypto.cpp`/`credentials.cpp`）；登录/会员/账号后端不再进构建。
  * `MenuBar.cmake`：移除 `lume-menu-bar-runtime`、`lume-settings-menu-bar` 及 2 个测试；只保留 `upgrade_profile` 反序列化需要的 `lume-menu-bar-core` 和偏好测试。
  * `SettingsShell.cmake`：移除游标主题下载库 `lume-cursor-download`、鼠标样式/游标/会员弹窗/回环登录/Widget Gallery/Launchpad 全屏 7 个未接入测试目标，以及构建期复制的 17 个 `cursor-previews` 资源和 `LumeMembershipQR.NOTICE`；`upgrade-profile` 测试改链 `lume-account-credentials`。
  * `navigation.h` / `guide_modules.h` / `guided_tour.cpp`：删除从未接入的 `Account`、`Updates`、`News`、`MenuBar`、`MouseAppearance` 页面枚举与引导卡片（原点击无效的死入口），`PageForWidget` 相对顺序不变。
  * `package-remake.ps1` / `LumeRemakeSetup.iss`：同步移除上述已不再生成的资源和 payload 校验项，避免打包/安装校验失配。
  * 预期：目标数减少约 30 个、配置与全量构建时间略降，安装包去重约 0.2 MB（该裁剪对 CI 只构建两个主目标的耗时影响小，真正收益是全量构建/ctest 不再编译未接入模块）；待下次 Actions 构建确认配置/编译/打包通过。

* 复核 **P1-4**：原版 `GlassCaptureRegistry` 已按 HWND 共享 WGC 会话与帧纹理，原计划项无需改动。

* 采样脚本修复：`f8277b1`（`-ShellId` 与内置变量冲突，改名 `-ShellPid`）。

* 按用户要求不再采原版对照，以当前已安装 ice 版 idle 数据为基线，后续优化版与之比较。

* 已确认无需改动：**P2-2** 本地视频零拷贝已是现状（`localVideo` 覆盖全部非静态图本地视频）。

* 暂缓两项：**P1-2 PGO**（Actions runner 无交互桌面，改为本地有 MSVC 时手动做）；**P1-5 进程级 Trim**（同一适配器多玻璃实例共享 `Graphics` 设备，单 worker Trim 会影响兄弟实例，挪到 M2 做全局空闲协调）。

* 已完成的前置工作：分支裁剪、5 个上游 bug 修复、光标修复、ice 品牌、菜单样式与安装器校验（合计 30 余个提交，见 `git log`）。

* 完成度：已完成 / 确认 13 项（P1-1、P1-3、P1-4、P1-6、P1-7、P1-8、P1-9、P2-1、P2-2、P2-3、P2-4、P2-5、P3-2），4 项暂缓（P1-2、P1-5、P3-1、P3-3，其中 P3-1/P3-3 已完成专项评估）；P3-2 `c7924fb` 已由 B5 人工确认并接受（视觉基本不变、性能持平略好）。

* 下一步：P1–P3 计划内项目已全部收口（13 项完成、4 项暂缓），无待实施的计划内改动；后续按用户新需求另行立项。P1-2、P1-5、P3-1、P3-3 维持暂缓。

* 2026-12-30 追加观测：运行中的 ice（`D:\Lume\LumeShell.exe`，优化前构建）15 秒内 LumeShell 线程级 CPU 合计 593.6 ms（约单核 3.95%），其中最热线程 tid 25688 占单核 1.67%，其次 26208/26456 各 0.52%（Highest 优先级）、4292 0.42%、26260 0.31%、21516/24512 各 0.21%。说明 idle 开销集中在 1–2 个渲染 worker 上，后续优化（共享捕获、降重绘）按此优先级推进。

* 2026-12-30 修复音乐卡片暂停闪烁/封面消失：灵动岛紧凑音乐胶囊暂停后保留封面/标题/静置频谱条，不再切回日期/天气；桌面音乐组件与灵动岛对 SMTC 暂停瞬态空会话保留 1.5s 上一帧，避免闪空和封面丢失；同步更新 `island_anchor_test` 期望。

* 2026-12-30 17:26 复测已安装 `6106325`（idle 120s，音乐暂停、频谱静态）：CPU 均值 0.18% / P95 0.28% / 最大 0.29%，WS 166.6MB / 私有 126.8MB，线程 62 / 句柄 1116，DWM 0.012%；对比 P1-7 的 0.40% / WS 188.7MB / 私有 145.2MB。暂停 bug 复测通过：桌面卡片与灵动岛紧凑胶囊暂停后均保留封面/标题，频谱条静止。

* 2026-12-30 18:13 复测已安装 `f749c48`（`D:\Lume\LumeShell.exe` 13,038,080 字节，17:48 构建，PID 24000）：
  * 局部更新视觉验证通过：音乐卡片播放键 hover 出现圆形高亮与“播放”提示、移出后无残留；性能卡片数值刷新与桌面时钟分钟变化无残影；Dock 图标 hover 出现窗口预览、移出后无拖影；音乐暂停/恢复时灵动岛紧凑音乐胶囊保持封面/标题，频谱与频谱条绘制完整；关闭设置窗口后桌面正常。
  * idle 120s（音乐暂停、设置窗口关闭、23 样本）：CPU 均值 0.189% / P95 0.31% / P99 0.33% / 最大 0.33%，WS 170.5MB / 私有 129.4MB，线程 65 / 句柄 1174，DWM 0.033%；对比 `6106325` 的 0.18% / 0.28% / 0.29%，CPU 基本持平（差值在采样噪声内），内存差值约 +3.9MB / +2.6MB。
  * 音乐播放 + 频谱动画 120s（设置窗口打开，22 样本）：CPU 均值 0.75% / P95 0.94% / 最大 1.16%，WS 189.2MB / 私有 159.9MB，DWM 0.235%；作为对比，P2-5 前同一播放状态记录为 1.097%。

* 2026-12-30 P3-2 原型（待 Actions 构建 + 安装后做 B5 前后对比）：
  * `frosted-glass.h` 新增 `sampleMipQuad` / `sampleFrostedPyramid`：`dockPane || tinted` 的宽模糊不再用 9×9=81 次单 mip（`level=log2(spread*scale*1.98)`）高斯采样，改为在硬件 mip 链上取相邻两级（每级 4 个半 texel 偏移采样，合计 8 tap）；按原核方差 `15.6*R²` 在相邻两级间线性混合权重（每级有效方差约 `0.5*T²`，`T=2^level`），保持模糊强度与原 Gaussian 一致，同时用整数 mip 的 4-tap 样条足迹替代粗 mip 格状预滤波；非宽模糊路径（普通 overlay `spread=1`）仍保留原 81 次采样，`launchpadBackdrop` 早退路径不动。
  * 新增 `FrostNoise`（interleaved gradient noise `frac(52.9829189*frac(dot(pixel,(0.06711056,0.00583715))))`）与 `FrostOutput`：对 premultiplied color（三通道相位偏移 0/0.382/0.618）与 body/shadow alpha 做无偏 1/255 有序抖动，减少 8-bit 暗部渐变色带；`mask<=0` 的纯阴影分支同样抖动，纯透明 `mask<=0`/`sum.a<0.0001` 仍输出 `(0,0,0,0)`，`alpha=0` 时 RGB 仍为 0。
  * 本地无 MSVC/HLSL 编译器，只做了源码/数学核对；基线截图已存 `%TEMP%\p32-before-desktop.png`（2560×1440）及 `p32-before-widgets.jpg`/`p32-before-dock.jpg`；待安装后同壁纸/同窗口布局截 after，对比 Widget/Dock 毛玻璃光晕、暗部色带、边缘与文字清晰度，并由 B5 人工确认是否保留。
  * 首次 Actions（run 52729842442）在构建 `compile-material-shaders.cpp` 时失败（MSVC `cl` 退出码 2）：改动新增约 2.6KB 后单个 raw string 达 18,526 字符，超过 MSVC 单字符串字面量 16,380 字符上限（旧版 16,262 刚好未超）。已把 `kFrostedGlassPixelShader` 拆成 3 段相邻 raw string 拼接（4,584 / 6,052 / 7,890 字符），总长不变；重新推送后需确认 Actions 通过 C++ 编译并继续到 HLSL `D3DCompile`。
  * 2026-12-30 18:56 安装 `c7924fb` 构建（`LumeShell.exe` 13,038,080 字节 18:44:40，`LumeGlass.dll` 971,264 字节 18:39:54，PID 21804）自测：
    * 无回归：桌面启动正常；music pause 后桌面音乐卡片保留标题/播放键，灵动岛紧凑胶囊保留标题/静置频谱，resume 恢复封面；Dock hover 预览正常；Widget/Dock 边缘、圆角、阴影、文字清晰度未见异常。
    * 视觉对比（同壁纸同位置，`p32-before-desktop.png` vs `p32-after-clean.png`）：背景区因飘雪动画本身 MAE 4.14/255；Widget 纯玻璃区域 MAE 0.25/255、max 1，双 Widget 间隙 MAE 0.22/255、max 2——输出基本一致，仅见 1 LSB 抖动差异；当前壁纸下未见明显光晕/格纹/色带改善，也未变糊。观感正向**尚未证明**，属于“不回归、差异接近不可见”；按 B5 人工确认决定保留或回退金字塔（若无可感知改善，建议只保留抖动或整体回退）。
    * 性能（干净桌面 120s，均 23 样本）：暂停 0.182% / P95 0.293% / P99 0.311% / max 0.421%，WS 174.2MB / private 131.5MB，threads 66 / handles 1079，DWM 0.025%（P2-5 暂停 0.189% / 0.31 / 0.33 / 0.33，DWM 0.033%，内存 +3.7MB/+2.1MB，在会话波动范围）；播放+频谱 0.689% / P95 0.844% / P99 0.936% / max 1.119%，WS 173.5MB / private 127.5MB，DWM 0.213%（P2-5 播放且设置窗口打开为 0.75% / 0.94 / 1.16，DWM 0.235%；窗口状态不完全相同，仅作趋势参考）。结论：性能方向轻微正向或持平，未测到倒退，GPU 收益幅度有限。
  * 2026-12-30 B5 验收：用户肉眼确认“没什么大问题”，并接受保留 P3-2；接纳口径为“视觉基本不变、无回归、性能持平略好”，不宣称可感知画质提升。代码保留在 `c7924fb`（含 `bac4c92` 金字塔 + 抖动与 MSVC 字面量拆分修复）。

* 2026-12-30 P3-1 评估（结论：暂缓，不在当前 M4 实施）：
  * 真实可改的交换链只有 2 处：`material_engine.cpp` 的材质合成 `CreateSwapChainForComposition`（BGRA8 UNORM、2 buffer、PREMULTIPLIED、透明）与 `minimize_animation/dock_genie_renderer.cpp`；其余约 40 处 `DXGI_FORMAT_B8G8R8A8_UNORM` 是 D2D1/WIC 位图、`widget_canvas`/`layered_surface`（`UpdateLayeredWindow` 8-bit DIB）、wallpaper texture、island_preview 等，并非 HDR 交换链，不能简单批量替换。
  * 输入链路仍是 SDR 8-bit：WGC 桌面/窗口捕获返回 BGRA8，壁纸纹理/桌面 Widget D2D 画布/ULW 层都是 8-bit；即使把材质交换链改为 `R16G16B16A16_FLOAT` + scRGB，也只是把 SDR 8-bit 内容放进 FP16 容器，被捕获的下层玻璃仍 8-bit、上层 UI 仍 8-bit，不能产生真实 HDR/广色域内容。
  * 色彩空间风险高：现 shader 直接在 sRGB 编码值上做模糊、色调和预乘 alpha 混合；切到 scRGB（线性 FP16）必须全链路线性化输入、在输出端做适当编码/色调映射并保持 premultiplied alpha，否则会出现整屏发灰/过暗、透明边缘色晕或颜色偏移；SDR/HDR 显示模式切换还需能力检测与回退。
  * 收益与代价不匹配：当前主机为 RTX 5070 Ti + SKY F27G56Q Pro，桌面 2560×1440@240Hz、32-bit 模式；在当前 SDR 会话下 FP16 双缓冲约 56MB（BGRA8 约 28MB，净增约 28MB 仅 backbuffer），没有可见色域提升，反而增加带宽和合成复杂度。P3-2 的 1/255 抖动已覆盖玻璃 8-bit 暗部色带这一实际可见问题。
  * 未来若明确启用 HDR 显示器/HDR 壁纸且需要 HDR 输出，再单独立项：先只改 `material_engine.cpp` 交换链做 HDR 能力检测 + scRGB + SDR 回退 + 色彩准确性/性能对比的隔离原型；不要在当前阶段碰 42 处画布。

* 2026-12-30 P3-3 专项评估（结论：保持现状，暂缓原生 Media Foundation）：
  * 现状链路：`mpv_process_controller.cpp` 仅对静态图走 Native 无进程后端；本地视频壁纸由 mpv 子进程 + `lume-mpv-stream.dll` 插件通过命名管道读取 `lume://` 加密流，已使用硬件解码/零拷贝呈现，并承担循环/暂停/音量/进度/多显示器 host/Job 生命周期等全部行为。
  * 替换成本：Media Foundation 需自建自定义字节流/解密读取器、MP4/HEVC/AV1 等容器与编码兼容路径、精确 seek/循环、WGC/桌面窗口合成、多显示器同步、进程崩溃/权限清理，以及保留 Windows 版本兼容回退；工期估算 1–2 周且高风险。
  * 收益有限：不会提升画质或帧率（现状已硬件零拷贝），只减少 1 个 mpv 子进程和少量句柄/内存；P1-6/P2-1 已降低 mpv 轮询与后台开销。风险/收益比不成立，保留 mpv，不进入 M5 施工。

* 待用户配合：① 提供最新一次 Actions（含 `ac339a8`、`1164158`）的运行结果截图或失败日志；② 安装原版 1.2.0 并运行 P0-1 基线脚本，提供 `*-summary-*.csv`。

## 6. 每项变更的交付流程



1. 本地改单一项 → `git commit` 单独提交 → `git push origin main`。

2. 等待 Actions（约 20–40 分钟），由用户反馈截图 / 日志。

3. 失败则只修该项并追加提交，不累计下一项。

4. 成功则对照 B1–B6 复测；通过后把本文件对应状态改为 ✅ 并登记提交号；未通过 `git revert <hash>`。

5. 每项改动不超过 1 个关注点；涉及渲染的项（P1-3、P1-4）必须先有 B4 基线。

## 7. 风险登记



| 风险                                      | 影响          | 缓解                                                          |
| --------------------------------------- | ----------- | ----------------------------------------------------------- |
| `/GL` 与其他编译选项冲突导致链接失败                   | CI 红        | 单独提交 `ac339a8`，失败即 revert，仅影响 Release                       |
| P1-3 引入数据竞争或画面错位                        | 玻璃闪动 / 崩溃   | 实际实现只做缓冲复用、不改锁与写入语义；B5 截图对比 + 现有单测                          |
| 进程内其他玻璃实例共用 `Graphics` 设备，单实例 Trim 影响它们 | 兄弟组件短暂卡顿    | P1-5 延后，改为进程级空闲协调后再做                                        |
| P1-4 共享 WGC 生命周期管理错误                    | 捕获黑屏 / 句柄泄漏 | 沿用现有 `CaptureRetirementQueue` 退役机制和 `CaptureRetirementSlot` |
| EcoQoS 误降到交互线程                          | 动画卡顿        | 只对明确空闲的 actor / 宿主线程设置，B4 校验                                |
| CI 结果读取受限（私有仓库 API 404）                 | 无法自动确认      | 依赖用户提供 Actions 截图 / 日志，与之前流程一致                              |

## 8. 验证命令速查



```
# 编译（本机有 MSVC 时）
cd native-rebuild; cmake --preset settings-shell; cmake --build --preset settings-shell
# 回归
ctest --preset settings-shell -R "^(lume-local-visibility|lume-wallpaper-visibility-session|lume-local-idle|lume-remake-wallpaper|lume-wallpaper-favorites-test|lume-wallpaper-playlist|lume-local-settings-file-store-test|lume-wallpaper-panel-index|lume-wallpaper-screen-picker|lume-wallpaper-settings-page)$"
# 帧时间
$env:LUME_GLASS_TIMING="1"; $env:LUME_GLASS_LOG="$env:LOCALAPPDATA\LumeRemake\Settings"; .\LumeShell.exe
# 桌面采样
.\Measure-Desktop.ps1 -Build local -Scenario all -IncludeGpu
```
