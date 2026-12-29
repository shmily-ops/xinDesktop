#include "apps/settings-shell/taskbar/taskbar_page.h"

namespace lume::remake {
namespace {
using labels::Text;
constexpr Text Recovery{L"原任务栏设置尚未完全恢复，请重试", L"原工作列設定尚未完全恢復，請重試", L"Taskbar settings were not fully restored. Try again."};
}

labels::Text TaskbarPage::Error() const {
    using E = taskbar::Error;
    switch (controller_.Status().state.error) {
    case E::None:
        return !controller_.Preferences().enabled && controller_.HasRecovery() ? Recovery : labels::Empty;
    case E::Load: return {L"无法读取任务栏设置，尚未应用", L"無法讀取工作列設定，尚未套用", L"Could not load taskbar settings. Settings have not been applied."};
    case E::Save: return {L"任务栏设置保存失败，请重试", L"工作列設定儲存失敗，請重試", L"Could not save taskbar settings. Please try again."};
    case E::Busy: return {L"任务栏由另一实例使用，请关闭后重试", L"工作列由另一個執行個體使用，請關閉後重試", L"Another instance owns the taskbar. Close it and try again."};
    case E::Unsupported: return {L"当前系统不支持此任务栏效果", L"目前系統不支援此工作列效果", L"This taskbar effect is not supported on this system."};
    case E::MissingPayload: return {L"任务栏组件缺失，请修复安装文件", L"工作列元件遺失，請修復安裝檔案", L"The taskbar component is missing. Repair the installation."};
    case E::PayloadIntegrity: return {L"任务栏组件校验失败，请修复安装文件", L"工作列元件驗證失敗，請修復安裝檔案", L"Taskbar component verification failed. Repair the installation."};
    case E::Conflict: return {L"其他任务栏工具正在使用任务栏，请关闭后重试", L"其他工作列工具正在使用工作列，請關閉後重試", L"Another taskbar tool is active. Close it and try again."};
    case E::Discover: return {L"正在等待 Windows 任务栏就绪", L"正在等候 Windows 工作列就緒", L"Waiting for the Windows taskbar."};
    case E::ReadAppearance: case E::ApplyAppearance:
        return {L"任务栏透明效果应用失败，请重试", L"工作列透明效果套用失敗，請重試", L"Could not apply taskbar transparency. Please try again."};
    case E::ReadAutoHide: case E::ApplyAutoHide:
        return {L"任务栏自动隐藏设置应用失败，请重试", L"工作列自動隱藏設定套用失敗，請重試", L"Could not apply taskbar auto-hide. Please try again."};
    case E::ReadVisibility: case E::ApplyVisibility:
        return {L"任务栏完全隐藏设置应用失败，请重试", L"工作列完全隱藏設定套用失敗，請重試", L"Could not completely hide the taskbar. Please try again."};
    case E::FrameworkInstall:
        return {L"任务栏所需 Windows 框架安装失败，请重试", L"工作列所需的 Windows 架構安裝失敗，請重試", L"Could not install the required Windows frameworks. Please try again."};
    case E::CoreAccessDenied:
        return {L"Windows 拒绝任务栏服务访问，已停止自动重试", L"Windows 拒絕工作列服務存取，已停止自動重試", L"Windows denied taskbar service access. Automatic retries have stopped."};
    case E::CoreRestartRequired:
        return {L"任务栏模块需要重新加载，请保存工作后重启 Windows", L"工作列模組需要重新載入，請儲存工作後重新啟動 Windows", L"The taskbar module must reload. Save your work and restart Windows."};
    case E::CoreAttachTimeout:
        return {L"任务栏服务连接超时，已停止自动重试", L"工作列服務連線逾時，已停止自動重試", L"Taskbar service connection timed out. Automatic retries have stopped."};
    case E::CoreEffectUnconfirmed:
        return {L"任务栏服务正在运行，但透明效果尚未确认", L"工作列服務正在執行，但透明效果尚未確認", L"The taskbar service is running. Transparency is not yet confirmed."};
    case E::CoreStop: case E::Recovery: return Recovery;
    case E::Cancelled: return {L"任务栏操作已取消", L"工作列操作已取消", L"Taskbar operation cancelled."};
    case E::SystemEffectsDisabled:
        return {L"当前运行模式未允许修改系统任务栏", L"目前執行模式未允許修改系統工作列", L"This mode does not allow system taskbar changes."};
    case E::CoreStart: case E::CoreExited: case E::CoreFailure: case E::Watch:
        return {L"任务栏服务未正常运行，请重试", L"工作列服務未正常執行，請重試", L"The taskbar service is not running correctly. Please try again."};
    }
    return labels::SettingsUnavailable;
}

bool TaskbarPage::Hit(PageBounds b, float x, float y) const {
    return !controller_.Busy() && SettingsPage::Hit(b, x, y);
}
bool TaskbarPage::Click(HWND hwnd, PageBounds b, float x, float y) {
    return !controller_.Busy() && SettingsPage::Click(hwnd, b, x, y);
}
bool TaskbarPage::Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) {
    if (controller_.Busy() && (key == VK_RETURN || key == VK_SPACE)) return true;
    return SettingsPage::Key(hwnd, b, key, scroll);
}

void TaskbarPage::Build() {
    const auto p = controller_.Preferences();
    rows_.Group({L"外观", L"外觀", L"Appearance"}, [this] {
        return controller_.SetTransparent(TaskbarController::Defaults().transparentTaskbar);
    });
    rows_.Switch({L"任务栏透明化", L"工作列透明化", L"Taskbar transparency"}, p.transparentTaskbar,
        [this](int on) { const bool ok = controller_.SetTransparent(on != 0); RebuildAfterCommit(); return ok; });
    rows_.Group({L"隐藏", L"隱藏", L"Hiding"}, [this] {
        return controller_.ResetHiding();
    });
    rows_.Switch({L"自动隐藏任务栏", L"自動隱藏工作列", L"Automatically hide taskbar"}, p.autoHideTaskbar,
        [this](int on) { const bool ok = controller_.SetAutoHide(on != 0); RebuildAfterCommit(); return ok; });
    if (p.autoHideTaskbar) {
        const Text options[]{
            {L"自动隐藏", L"自動隱藏", L"Auto-hide"},
            {L"完全隐藏", L"完全隱藏", L"Completely hidden"}};
        rows_.Choice({L"隐藏行为", L"隱藏行為", L"Hiding behavior"},
            {options[0].For(language_), options[1].For(language_)},
            p.hideBehavior == taskbar::HideBehavior::FullyHidden ? 1 : 0,
            [this](int value) {
                const bool ok = controller_.SetHideBehavior(value ? taskbar::HideBehavior::FullyHidden : taskbar::HideBehavior::AutoHide);
                RebuildAfterCommit();
                return ok;
            });
    }
    if (controller_.Status().state.error != taskbar::Error::None || (!p.enabled && controller_.HasRecovery())) {
        rows_.Group({L"恢复", L"恢復", L"Recovery"});
        rows_.Action({L"重试", L"重試", L"Try again"},
            [this](int) { const bool ok = controller_.Retry(); RebuildAfterCommit(); return ok; });
    }
}
} // namespace lume::remake
