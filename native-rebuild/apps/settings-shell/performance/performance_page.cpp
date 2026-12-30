#include "apps/settings-shell/performance/performance_page.h"

namespace lume::remake {
namespace {
using labels::Text;

struct Option {
    const char* value;
    Text label;
};

constexpr Option FullscreenPlayback[]{
    {"stop", {L"停止并释放内存", L"停止並釋放記憶體", L"Stop and free memory"}},
    {"pause", {L"暂停壁纸", L"暫停桌布", L"Pause wallpaper"}},
    {"ignore", {L"继续播放", L"繼續播放", L"Keep playing"}},
};
constexpr Option Playback[]{
    {"pause", {L"暂停壁纸", L"暫停桌布", L"Pause wallpaper"}},
    {"ignore", {L"继续播放", L"繼續播放", L"Keep playing"}},
};
constexpr Option Scope[]{
    {"per-display", {L"每个屏幕分别判断", L"每個螢幕分別判斷", L"Handle each display separately"}},
    {"all", {L"任一屏幕触发时暂停全部屏幕", L"任一螢幕觸發時暫停所有螢幕", L"Pause all if any display triggers"}},
};
constexpr Option Algorithm[]{
    {"foreground", {L"前台应用", L"前景應用程式", L"Foreground app"}},
    {"all", {L"所有应用", L"所有應用程式", L"All apps"}},
    {"grid", {L"多窗口完全遮挡", L"多視窗完全遮擋", L"Full coverage"}},
};
} // namespace

void PerformancePage::SetStatus(bool busy, labels::Text error) {
    busy_ = busy;
    statusError_ = error;
    rows_.SetError(false);
}

labels::Text PerformancePage::Error() const {
    return *statusError_.simplified ? statusError_ : rows_.Error();
}

bool PerformancePage::Hit(PageBounds b, float x, float y) const {
    return !busy_ && SettingsPage::Hit(b, x, y);
}

bool PerformancePage::Click(HWND hwnd, PageBounds b, float x, float y) {
    return !busy_ && SettingsPage::Click(hwnd, b, x, y);
}

bool PerformancePage::Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) {
    if (busy_ && (key == VK_RETURN || key == VK_SPACE)) return true;
    return SettingsPage::Key(hwnd, b, key, scroll);
}

bool PerformancePage::Save(const Settings& next) {
    if (busy_) return false;
    statusError_ = labels::Empty;
    return next == current_ || (save_ && save_(next));
}

void PerformancePage::Build() {
    const auto choice = [this](Text label, std::string Settings::*field, const auto& options) {
        std::vector<std::wstring> names;
        int selected = 0;
        for (const auto& option : options) {
            if (current_.*field == option.value) selected = static_cast<int>(names.size());
            names.emplace_back(option.label.For(language_));
        }
        rows_.Choice(label, std::move(names), selected, [this, field, &options](int index) {
            // The popup runs a message loop. Preserve any other settings
            // confirmed while it was open.
            auto next = current_;
            next.*field = options[index].value;
            return Save(next);
        });
    };

    rows_.Group({L"动态壁纸播放", L"動態桌布播放", L"Live wallpaper playback"}, [this] {
        auto next = current_;
        const Settings defaults;
        next.fullscreenBehavior = defaults.fullscreenBehavior;
        next.focusBehavior = defaults.focusBehavior;
        next.batteryBehavior = defaults.batteryBehavior;
        next.powerSaverBehavior = defaults.powerSaverBehavior;
        next.remoteDesktopBehavior = defaults.remoteDesktopBehavior;
        next.restartAfterLockScreen = defaults.restartAfterLockScreen;
        return Save(next);
    });
    choice({L"其他应用全屏时", L"其他應用程式全螢幕時", L"When another app is full screen"},
        &Settings::fullscreenBehavior, FullscreenPlayback);
    choice({L"其他应用获得焦点时", L"其他應用程式取得焦點時", L"When another app is in focus"},
        &Settings::focusBehavior, Playback);
    choice({L"使用电池供电时", L"使用電池供電時", L"When running on battery"},
        &Settings::batteryBehavior, Playback);
    choice({L"Windows 节能模式开启时", L"Windows 節能模式開啟時", L"When Windows Energy Saver is on"},
        &Settings::powerSaverBehavior, Playback);
    choice({L"使用远程桌面时", L"使用遠端桌面時", L"When using Remote Desktop"},
        &Settings::remoteDesktopBehavior, Playback);
    rows_.Switch({L"从锁屏返回后恢复壁纸", L"解除鎖定後恢復桌布", L"Resume wallpaper after unlocking"},
        current_.restartAfterLockScreen, [this](int on) {
            auto next = current_;
            next.restartAfterLockScreen = on != 0;
            return Save(next);
        });

    rows_.Group({L"屏幕与暂停检测", L"螢幕與暫停偵測", L"Displays and pause detection"}, [this] {
        auto next = current_;
        const Settings defaults;
        next.displayPausePolicy = defaults.displayPausePolicy;
        next.algorithm = defaults.algorithm;
        return Save(next);
    });
    choice({L"暂停范围", L"暫停範圍", L"Pause scope"}, &Settings::displayPausePolicy, Scope);
    choice({L"暂停算法", L"暫停演算法", L"Pause algorithm"}, &Settings::algorithm, Algorithm);
}

} // namespace lume::remake
