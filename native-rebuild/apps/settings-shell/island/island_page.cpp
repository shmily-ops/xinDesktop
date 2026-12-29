#include "apps/settings-shell/island/island_page.h"

namespace lume::remake {
namespace {
using labels::Text;
using namespace platform::windows;
constexpr Text Description{
    L"在屏幕顶部显示正在播放的音乐、通知和文件架。\n可选择点击展开或悬停展开。",
    L"在螢幕頂部顯示正在播放的音樂、通知和檔案架。\n可選擇按一下展開或懸停展開。",
    L"See music, notifications and files at the top of your screen. Choose whether to expand the island by clicking or hovering."};
constexpr Text Appearance{L"外观", L"外觀", L"Appearance"};
constexpr Text Animation{L"动画", L"動畫", L"Animation"};
constexpr Text Style{L"样式", L"樣式", L"Style"};
constexpr Text Capsule{L"胶囊", L"膠囊", L"Capsule"};
constexpr Text Notch{L"刘海", L"瀏海", L"Notch"};
constexpr Text Material{L"材质", L"材質", L"Material"};
constexpr Text Liquid{L"液态", L"液態", L"Liquid"};
constexpr Text Frosted{L"磨砂", L"磨砂", L"Frosted"};
constexpr Text OpenMode{L"打开方式", L"開啟方式", L"Expansion mode"};
constexpr Text ClickToExpand{L"点击展开", L"按一下展開", L"Click to expand"};
constexpr Text HoverToExpand{L"悬停展开", L"懸停展開", L"Hover to expand"};
constexpr Text Delay{L"悬停延迟", L"懸停延遲", L"Hover delay"};
constexpr Text Speed{L"展开 / 收缩速度", L"展開 / 收合速度", L"Expand / collapse speed"};
constexpr Text Slow{L"非常慢", L"非常慢", L"Very slow"};
constexpr Text Moderate{L"适中", L"適中", L"Moderate"};
constexpr Text Fast{L"非常快", L"非常快", L"Very fast"};
constexpr Text Bounce{L"弹动幅度", L"彈動幅度", L"Bounce amount"};
constexpr Text Subtle{L"轻微", L"輕微", L"Subtle"};
constexpr Text Normal{L"常规", L"一般", L"Normal"};
constexpr Text Bouncy{L"弹动", L"彈動", L"Bouncy"};
constexpr Text Scale{L"灵动岛大小", L"動態島大小", L"Island size"};
constexpr Text Smaller{L"较小", L"較小", L"Small"};
constexpr Text Bigger{L"较大", L"較大", L"Large"};
constexpr Text Monitor{L"显示器", L"顯示器", L"Display"};
constexpr Text Primary{L"主显示器", L"主顯示器", L"Main display"};
constexpr Text All{L"所有显示器", L"所有顯示器", L"All displays"};
constexpr Text Offline{L"未连接（暂用主显示器）", L"未連接（暫用主顯示器）", L"Offline (using main display)"};
constexpr Text Playback{L"播放弹出", L"播放彈出", L"Show on playback"};
constexpr Text PlaybackNote{L"开始播放、切换歌曲或复制内容时显示灵动岛。", L"開始播放、切換歌曲或複製內容時顯示動態島。",
    L"Show when playback starts, tracks change or you copy items."};
constexpr Text AutoHide{L"空闲时自动隐藏", L"閒置時自動隱藏", L"Hide when idle"};
constexpr Text Fullscreen{L"全屏时隐藏", L"全螢幕時隱藏", L"Hide in full screen"};
constexpr Text DisplayLayer{L"显示层级", L"顯示層級", L"Display layer"};
constexpr Text DesktopLayer{L"桌面层", L"桌面層", L"Desktop layer"};
constexpr Text AboveApplications{L"应用上方", L"應用程式上方", L"Above applications"};
constexpr Text Defaults{L"恢复默认", L"還原預設", L"Defaults"};
constexpr Text RestoreAll{L"全部恢复默认", L"全部還原預設", L"Restore all defaults"};

std::wstring DelayLabel(int ms) {
    if (ms == 1000) return L"1s";
    return L"0." + std::to_wstring(ms % 100 ? ms / 10 : ms / 100) + L"s";
}
}

void IslandPage::Build() {
    const auto tr = [this](Text t) { return t.For(language_); };
    rows_.Group(labels::Island, [this] {
        RebuildAfterCommit();
        return island_.SetEnabled(IslandController::DefaultEnabled);
    });
    rows_.Switch(labels::Island, island_.Enabled(), [this](int on) {
        RebuildAfterCommit();
        return island_.SetEnabled(on != 0);
    }, Description, true);
    if (!island_.Enabled() && !guidePreview_) return;

    rows_.Group(labels::IslandWidgets);
    rows_.Disclosure(labels::IslandWidgets, openWidgets_);
    rows_.Disclosure(labels::IslandFeatures, openFeatures_);

    // Capture only the member being changed. Read the latest snapshot on commit
    // so e.g. a material change from the island's own menu is preserved.
    const auto edit = [this](auto assign) {
        return [this, assign](int value) {
            auto next = island_.Display();
            assign(next, value);
            return island_.SetDisplay(next);
        };
    };
    const auto flag = [&](Text label, bool IslandDisplay::*field, Text note = labels::Empty) {
        rows_.Switch(label, island_.Display().*field,
            edit([field](IslandDisplay& next, int on) { next.*field = on != 0; }), note);
    };
    const auto& d = island_.Display();
    rows_.Group(Appearance, [this] { return island_.ResetAppearance(); });
    rows_.Choice(Style, {tr(Capsule), tr(Notch)}, d.shape == IslandShape::Capsule ? 0 : 1,
        edit([](IslandDisplay& next, int i) { next.shape = i == 0 ? IslandShape::Capsule : IslandShape::Standard; }));
    rows_.Choice(Material, {tr(Liquid), tr(Frosted), tr(labels::IslandStandardMaterial)},
        d.material == IslandMaterial::Liquid ? 0 : d.material == IslandMaterial::Frosted ? 1 : 2,
        edit([](IslandDisplay& next, int i) {
            next.material = i == 0 ? IslandMaterial::Liquid : i == 1 ? IslandMaterial::Frosted : IslandMaterial::None;
        }));
    rows_.Slider(Scale, Smaller, Bigger, 70, 150, 5, d.scalePercent,
        edit([](IslandDisplay& next, int v) { next.scalePercent = v; }));

    rows_.Group(Animation, [this] { return island_.ResetAnimation(); });
    rows_.Choice(OpenMode, {tr(ClickToExpand), tr(HoverToExpand)}, d.hoverExpand ? 1 : 0,
        edit([](IslandDisplay& next, int i) { next.hoverExpand = i == 1; }));
    rows_.Slider(Delay, labels::Empty, labels::Empty, 100, 1000, 50, d.hoverDelayMs,
        edit([](IslandDisplay& next, int ms) { next.hoverDelayMs = SnapIslandHoverDelay(ms); }), DelayLabel);
    rows_.Choice(Speed, {tr(Slow), tr(Moderate), tr(Fast)}, static_cast<int>(d.animationSpeed),
        edit([](IslandDisplay& next, int i) { next.animationSpeed = static_cast<IslandAnimationSpeed>(i); }));
    rows_.Choice(Bounce, {tr(Subtle), tr(Normal), tr(Bouncy)}, static_cast<int>(d.bounce),
        edit([](IslandDisplay& next, int i) { next.bounce = static_cast<IslandBounce>(i); }));

    rows_.Group(labels::General, [this] { return island_.ResetGeneral(); });
    const auto& monitors = island_.Monitors();
    std::vector<std::wstring> names{tr(Primary), tr(All)};
    for (const auto& m : monitors) {
        const auto number = std::to_wstring(names.size() - 1);
        names.push_back(number + L" · " + (m.friendlyName.empty() ? m.device : m.friendlyName));
    }
    const int connected = DisplayMonitorSelection(monitors, d.screen, d.screenIdentity);
    int selected = d.screen <= 0 ? d.screen + 1 : connected + 1;
    if (d.screen > 0 && !connected) {
        selected = static_cast<int>(names.size());
        names.emplace_back(tr(Offline));
    }
    rows_.Choice(Monitor, std::move(names), selected, [this](int choice) {
        const auto& screens = island_.Monitors();
        if (choice > static_cast<int>(screens.size()) + 1) return true;
        auto next = island_.Display();
        next.screen = choice - 1;
        next.screenIdentity = choice < 2 ? L"" : DisplayMonitorIdentity(screens[choice - 2]);
        return island_.SetDisplay(next);
    });
    flag(Playback, &IslandDisplay::autoPopupEnabled, PlaybackNote);
    flag(AutoHide, &IslandDisplay::autoHide);
    flag(Fullscreen, &IslandDisplay::hideFullscreen);
    rows_.Choice(DisplayLayer, {tr(DesktopLayer), tr(AboveApplications)}, d.topmost ? 1 : 0,
        edit([](IslandDisplay& next, int i) { next.topmost = i == 1; }));

    // The group reset links above only cover their own rows; compact slots,
    // widget order and styles live on other pages, so offer one full reset.
    rows_.Group(Defaults);
    rows_.Action(RestoreAll, [this](int) {
        RebuildAfterCommit();
        return island_.ResetAll();
    });
}

}
