#include "apps/settings-shell/desktop_icons/desktop_icons_page.h"

namespace lume::remake {
namespace {
using labels::Text;
using platform::windows::DesktopIconsError;
std::wstring Seconds(int value) { return std::to_wstring(value) + L" 秒"; }
std::wstring SecondsEn(int value) { return std::to_wstring(value) + L" s"; }

Text Hint(const shell::DesktopIconsStatus& status) {
    const auto& state = status.state;
    if (state.running && !state.desktops)
        return {L"正在等待桌面就绪…", L"正在等候桌面就緒…", L"Waiting for the desktop…"};
    if (state.preferences.fullyHidden)
        return {L"始终隐藏桌面图标，双击也不会显示。", L"一律隱藏桌面圖示，按兩下也不會顯示。",
            L"Keep desktop icons hidden, even on double-click."};
    if (state.preferences.manuallyHidden && state.running)
        return {L"图标已手动隐藏，双击桌面空白处即可显示。", L"圖示已手動隱藏，在桌面空白處按兩下即可顯示。",
            L"Icons are hidden. Double-click an empty area of the desktop to show them."};
    return {L"双击桌面空白处，隐藏或显示图标。", L"在桌面空白處按兩下，隱藏或顯示圖示。",
        L"Double-click an empty area of the desktop to hide or show icons."};
}
}

labels::Text DesktopIconsPage::Error() const {
    const auto status = session_.Snapshot();
    switch (status.state.error) {
    case DesktopIconsError::Save: return labels::SettingsSaveFailed;
    case DesktopIconsError::Startup:
        return {L"图标服务未能启动，请重试", L"圖示服務未能啟動，請重試", L"Could not start the icon service. Try again."};
    case DesktopIconsError::InputBusy:
        return {L"输入监听正被占用，请重试", L"輸入監聽正在使用中，請重試", L"Input monitoring is in use. Try again."};
    case DesktopIconsError::Visibility:
        return {L"桌面暂未响应，正在重试", L"桌面暫未回應，正在重試", L"Waiting for the desktop to respond."};
    case DesktopIconsError::Rollback:
        return {L"桌面图标尚未恢复，请再次关闭此功能", L"桌面圖示尚未還原，請再次關閉此功能",
            L"Icons were not restored. Try turning this feature off again."};
    case DesktopIconsError::None: break;
    }
    if (status.loaded == desktop_icons::LoadState::Failed)
        return {L"无法读取图标设置，暂未启用", L"無法讀取圖示設定，暫未啟用", L"Could not load icon settings. Icon hiding is off."};
    if (status.loaded == desktop_icons::LoadState::Recovered)
        return {L"已从备份恢复设置", L"已從備份還原設定", L"Settings restored from backup."};
    return SettingsPage::Error();
}

bool DesktopIconsPage::Commit(desktop_icons::Preferences next) {
    const bool saved = session_.Apply(next);
    RebuildAfterCommit();
    return saved;
}

SettingsRows::Commit DesktopIconsPage::Toggle(bool desktop_icons::Preferences::*field) {
    return [this, field](int on) {
        auto next = session_.Snapshot().state.preferences;
        next.*field = on != 0;
        return Commit(next);
    };
}

void DesktopIconsPage::Build() {
    const auto status = session_.Snapshot();
    const auto p = status.state.preferences;
    rows_.Group(labels::IconHiding, [this] {
        return session_.Apply(DefaultDesktopIconsPreferences(session_.Snapshot().state.preferences.manuallyHidden));
    });
    rows_.Switch({L"启用图标隐藏", L"啟用圖示隱藏", L"Enable icon hiding"}, p.enabled,
        Toggle(&desktop_icons::Preferences::enabled),
        Hint(status), language_ == "en");
    constexpr Text doubleClick{L"双击隐藏", L"按兩下隱藏", L"Double-click to hide"};
    constexpr Text fullyHidden{L"完全隐藏", L"完全隱藏", L"Always hidden"};
    rows_.Choice({L"隐藏方式", L"隱藏方式", L"Hiding mode"},
        {doubleClick.For(language_), fullyHidden.For(language_)}, p.fullyHidden,
        Toggle(&desktop_icons::Preferences::fullyHidden));
    if (!p.fullyHidden) BuildAutoHide(p);
    if (p.enabled && !status.state.running) {
        rows_.Group({L"恢复", L"恢復", L"Recovery"});
        rows_.Action({L"重试", L"重試", L"Try again"}, [this](int) { return Commit(session_.Snapshot().state.preferences); });
    }
}

void DesktopIconsPage::BuildAutoHide(const desktop_icons::Preferences& p) {
    rows_.Switch({L"空闲时隐藏图标", L"閒置時隱藏圖示", L"Hide icons when idle"}, p.enableAutoHide,
        Toggle(&desktop_icons::Preferences::enableAutoHide));
    if (p.enableAutoHide) {
        rows_.Slider({L"隐藏延迟", L"隱藏延遲", L"Hide after"}, labels::Empty, labels::Empty, 3, 60, 1,
            p.autoHideDelay, [this](int value) {
                auto next = session_.Snapshot().state.preferences;
                next.autoHideDelay = value;
                return session_.Apply(next);
            }, language_ == "en" ? SecondsEn : Seconds);
        rows_.Switch({L"任意输入时恢复图标", L"任意輸入時還原圖示", L"Show icons on any input"}, p.showIconsOnAnyInput,
            Toggle(&desktop_icons::Preferences::showIconsOnAnyInput),
            {L"手动隐藏的图标仍需双击桌面空白处显示。", L"手動隱藏的圖示仍需在桌面空白處按兩下才會顯示。",
                L"Manually hidden icons stay hidden until you double-click the desktop."}, language_ == "en");
    }
}
}
