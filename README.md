# Lume Desktop 1.2.0

这里是 Lume 1.2.0 的 Windows 原生客户端、测试和安装器工程。可以直接从源码编译 `LumeShell.exe`，也可以用正式版中的固定运行依赖生成本地安装包。

**下载源码**：请使用本仓库的 [1.2.0 客户端源码 ZIP](https://github.com/HloongDev/Lumedesktop/releases/download/v1.2.0/Lume-1.2.0-source.zip) 或克隆 `main`。早期 `v1.2.0` 标签的 GitHub 自动压缩包只包含部分模块。

**安装软件**：在 [1.2.0 发布页](https://github.com/HloongDev/Lumedesktop/releases/tag/v1.2.0) 下载已签名的 `LumeSetup-1.2.0.exe`。个性化材质目前仅支持 **Windows 11 25H2 之后的版本**。

## 快速开始

准备好[构建环境](BUILDING.md)后，在源码根目录打开 PowerShell：

```powershell
# 仅编译客户端
.\Build.cmd

# 编译并生成本地安装包。将路径换成已下载的正式版安装器，无需安装。
.\Build.cmd -Installer "D:\Downloads\LumeSetup-1.2.0.exe"
```

打包时会校验并导入任务栏运行依赖、播放器、DirectX 组件和字体。主程序、图标宿主、安装辅助程序、玻璃材质、最小化动画及壁纸插件由本地编译。自编译版本没有官方签名，也不自动注册需要签名的 Windows 通知身份。详细的输入、验收方法和差异见[构建说明](BUILDING.md)。

## 源码入口

| 内容 | 位置 |
| --- | --- |
| 主程序、设置界面、会员对话框 | [原生主入口](native-rebuild/apps/settings-shell/main.cpp) · [界面](native-rebuild/apps/settings-shell/) |
| Dock、启动台、顶部菜单栏 | [Dock](native-rebuild/platform/windows/dock/) · [菜单栏](native-rebuild/platform/windows/menu_bar/) |
| 灵动岛、桌面组件、鼠标美化 | [灵动岛](native-rebuild/apps/settings-shell/island/) · [组件](native-rebuild/apps/settings-shell/widgets/) · [鼠标](native-rebuild/apps/settings-shell/mouse/) |
| 账号、壁纸和设置 | [账号客户端](native-rebuild/core/account/) · [壁纸](native-rebuild/apps/settings-shell/wallpaper/) · [共享会话](native-rebuild/apps/shell/) |
| 安装与升级 | [打包脚本](native-rebuild/tests/scripts/package-remake.ps1) · [安装器](native-rebuild/packaging/LumeRemakeSetup.iss) |

在线功能仍需连接对应服务，并遵循账号权限。服务端、运营工具、真实用户数据和签名凭据不属于本仓库。

[更新记录](CHANGELOG.md) · [源码版本](SOURCE-REVISION.txt) · [第三方许可](THIRD-PARTY.md)

## 许可

Copyright (C) 2026 Lume 作者

本仓库中由 Lume 作者编写的代码按 [GNU Affero General Public License 第 3 版（AGPL-3.0）](LICENSE) 发布。你可以按许可条款使用、研究、修改和再分发这些代码。本程序按现状提供，不提供任何担保。第三方组件保留各自的许可。

本授权不包括使用 “Lume” 名称、标志和图标的权利。分发修改版时，请使用你自己的名称和图标。
