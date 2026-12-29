# 第三方组件与来源

Lume Desktop 1.2.0 的自有客户端代码采用 [AGPL-3.0](LICENSE)。第三方代码、数据、字体和图像保留各自的许可及署名。下表区分随源码提供的内容和打包时另行导入的文件。

## 源码、数据与资源

| 组件 | 用途与来源 | 许可与署名 |
| --- | --- | --- |
| nlohmann/json 3.9.1 | [JSON 读写](native-rebuild/licenses/nlohmann-json-SOURCES.md) | [MIT](native-rebuild/licenses/nlohmann-json-LICENSE.txt) |
| Project Nayuki QR Code generator 1.8.0 | [原生二维码](native-rebuild/vendor/qrcodegen/SOURCE.md) | [MIT](native-rebuild/vendor/qrcodegen/LICENSE.txt) |
| miniz 3.0.2 | [有大小限制的解压](native-rebuild/vendor/miniz/SOURCES.md) | [MIT](native-rebuild/vendor/miniz/LICENSE) |
| lunar-javascript 1.7.7 | [农历](native-rebuild/core/calendar/lunar_data.sources.json)、[黄历](native-rebuild/core/almanac/almanac_data.sources.json)、[方位](native-rebuild/core/almanac/almanac_directions.sources.json) | [MIT](native-rebuild/licenses/lunar-javascript-LICENSE.txt)，6tail |
| GeoNames Gazetteer | [天气地点数据及整理方法](native-rebuild/ui/assets/sources/GeoNames-China-weather-locations.md) | CC BY 4.0，GeoNames |
| OpenCC 数据、opencc-js | [天气地名简繁转换](native-rebuild/licenses/opencc-data-SOURCES.md) | [Apache-2.0](native-rebuild/licenses/opencc-data-LICENSE.txt)、[MIT](native-rebuild/licenses/opencc-js-LICENSE.txt) 及[第三方声明](native-rebuild/licenses/opencc-js-THIRD_PARTY_LICENSES.md) |
| 原生组件菜单、颜色选择器和位置编辑器 | [来源与移植说明](native-rebuild/platform/windows/widget_ui/SOURCES.md) | [原组件宿主的 GPL 许可文本](native-rebuild/platform/windows/widget_ui/LICENSE) |
| ybouane/liquidglass、iyinchao/liquid-glass-studio、Kyant0/AndroidLiquidGlass | [玻璃边缘与曲面透镜的 HLSL 实现](native-rebuild/platform/windows/material/materials/liquid-glass.h) | [前两项为 MIT，第三项为 Apache-2.0；署名与修改说明](native-rebuild/platform/windows/material/LumeGlass.NOTICE) |
| macos-minimize-animation 3.1.2 | [最小化动画](native-rebuild/platform/windows/minimize_animation/SOURCES.md) | [MIT](native-rebuild/platform/windows/minimize_animation/NOTICE.md)，Abdullah Masood、Potassiumuncher |
| MediaDuet | 灵动岛的网易云桌面播放器进度控制 | [MIT 与移植说明](native-rebuild/platform/windows/dynamic_island/LumeMusic.NOTICE)，TIANLI0 |
| Folia Major、`@neteasecloudmusicapienhanced/api` 4.41.1 | [在线音乐协议来源](native-rebuild/platform/windows/music_providers/ONLINE_PROVENANCE.md)及[移植范围](native-rebuild/platform/windows/music_providers/FOLIA-PLAYBACK-SOURCES.md) | [AGPL-3.0](LICENSE)、[MIT](native-rebuild/platform/windows/music_providers/NETEASE-API-LICENSE.txt) |
| mpv 客户端接口 | [壁纸流插件](native-rebuild/platform/windows/wallpaper/lume_mpv_stream.cpp)使用的头文件 | ISC，见 [client.h](native-rebuild/vendor/mpv-include/mpv/client.h) 和 [stream_cb.h](native-rebuild/vendor/mpv-include/mpv/stream_cb.h) |

界面素材的来源另见[天气图标](native-rebuild/platform/windows/weather/assets/SOURCES.md)、[灵动岛导航](native-rebuild/platform/windows/dynamic_island/assets/SOURCES.md)和[黄历卡片](native-rebuild/ui/assets/sources/island-chinese-almanac.md)。

## 打包时导入的文件

[构建脚本](Build.ps1)从官方 1.2.0 安装包或对应的已安装目录读取并校验以下 46 个文件。源码仓库提供相关接口、补丁和说明，不附带这些运行时二进制文件或字体。

- **任务栏（38 个文件）**：[导入脚本](Prepare-Taskbar.ps1)校验任务栏核心、依赖、配置及许可文件。核心基于 TranslucentTB 2026.2，保留 2026.1 的便携版资源与目录名。见 [GPL-3.0](native-rebuild/vendor/taskbar-runtime/2026.1/LICENSE.md)、[上游与改动](native-rebuild/vendor/taskbar-runtime/2026.1/NOTICE.md)、[构建说明](native-rebuild/vendor/taskbar-runtime/2026.1/SOURCE.md)及 [Lume 补丁](native-rebuild/vendor/taskbar-runtime/2026.1/lume-taskbar-core.patch)。微软组件另见 [Visual C++ 运行库](native-rebuild/vendor/taskbar-runtime/2026.1/MSVC-RUNTIME-SOURCES.md)、[VCLibs 与 Microsoft.UI.Xaml](native-rebuild/vendor/taskbar-runtime/2026.1/FRAMEWORKS-SOURCES.md)和 [WinUI 许可](native-rebuild/vendor/taskbar-runtime/2026.1/WINUI-LICENSE.txt)。
- **动态壁纸（2 个文件）**：[运行时导入脚本](Prepare-Runtime.ps1)校验 `mpv.exe` 和微软的 `d3dcompiler_43.dll`。播放器及其 FFmpeg、libplacebo 依赖的许可取决于实际构建，不能套用上述接口头文件的 ISC 许可。
- **时钟字体（6 个文件）**：同一脚本校验 [Welfare](native-rebuild/ui/assets/sources/Welfare.md) 的 GeosansLight、Ruthligos，[Mond](native-rebuild/ui/assets/sources/Mond.md) 的 Anurati、Quicksand，以及 [Inside Dream](native-rebuild/ui/assets/sources/Inside%20Dream.md) 的 Allura、Futurist Fixed-width。Allura、Quicksand 使用 SIL OFL 1.1。其余四款字体和[时钟皮肤布局](native-rebuild/platform/windows/clock/SOURCES.md)的再分发许可须分别向权利人确认。
