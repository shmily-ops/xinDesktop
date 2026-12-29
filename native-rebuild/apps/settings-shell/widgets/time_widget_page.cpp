#include "apps/settings-shell/widgets/time_widget_page.h"
#include "apps/shell/widget_style_access.h"

#include "core/clock/clock_types.h"
#include "core/ui/page_bridge.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

namespace lume::remake {
namespace {
using labels::Text;

constexpr Text AddToDesktop{L"添加到桌面", L"加入桌面", L"Add to desktop"};
constexpr Text Instances{L"组件实例", L"元件執行個體", L"Widget instance"};
constexpr Text Appearance{L"外观", L"外觀", L"Appearance"};
constexpr Text Style{L"时间样式", L"時間樣式", L"Clock style"};
constexpr Text Material{L"材质", L"材質", L"Material"};
constexpr Text None{L"无", L"無", L"None"};
constexpr Text Liquid{L"液态玻璃", L"液態玻璃", L"Liquid glass"};
constexpr Text Frosted{L"磨砂玻璃", L"磨砂玻璃", L"Frosted glass"};
constexpr Text Size{L"大小", L"大小", L"Size"};
constexpr Text Color{L"组件颜色", L"元件顏色", L"Widget color"};
constexpr Text Position{L"位置", L"位置", L"Position"};
constexpr Text Custom{L"自定义", L"自訂", L"Custom"};
constexpr Text Center{L"居中", L"置中", L"Center"};
constexpr Text CenterHorizontal{L"水平居中", L"水平置中", L"Center horizontally"};
constexpr Text Shape{L"外观圆角", L"外觀圓角", L"Appearance corner radius"};
constexpr Text LoadError{
    L"无法读取时间组件设置，原文件已保留。",
    L"無法讀取時間元件設定，原始檔案已保留。",
    L"Could not read time widget settings. The existing file was preserved."};
constexpr Text RuntimeError{
    L"桌面时钟启动失败，请检查字体和安装文件。",
    L"桌面時鐘啟動失敗，請檢查字型和安裝檔案。",
    L"Could not start the desktop clock. Check the fonts and installation files."};
constexpr Text RollbackError{
    L"时钟恢复失败，请重新启用组件。",
    L"時鐘還原失敗，請重新啟用元件。",
    L"Could not restore the clock. Try enabling the widget again."};

struct StyleOption {
    const char* value;
    lume::ui::PageCommand command;
    Text label;
};

constexpr StyleOption Styles[]{
    {"welfare", lume::ui::PageCommand::ClockWelfare,
        {L"样式一", L"樣式一", L"Style 1"}},
    {"mond", lume::ui::PageCommand::ClockMond,
        {L"样式二", L"樣式二", L"Style 2"}},
    {"insideDream", lume::ui::PageCommand::ClockInsideDream,
        {L"样式三", L"樣式三", L"Style 3"}},
    {"simple", lume::ui::PageCommand::ClockSimple,
        {L"样式四", L"樣式四", L"Style 4"}},
    {"largeDate", lume::ui::PageCommand::ClockLargeDate,
        {L"样式五", L"樣式五", L"Style 5"}},
    {"analogClassic", lume::ui::PageCommand::ClockAnalogClassic,
        {L"时钟·经典", L"時鐘·經典", L"Clock · Classic"}},
    {"digitalCard", lume::ui::PageCommand::ClockDigitalCard,
        {L"时钟·数字", L"時鐘·數字", L"Clock · Digital"}},
    {"analogMinimal", lume::ui::PageCommand::ClockAnalogMinimal,
        {L"时钟·简约", L"時鐘·簡約", L"Clock · Minimal"}},
    {"analogSquare", lume::ui::PageCommand::ClockAnalogSquare,
        {L"时钟·方形", L"時鐘·方形", L"Clock · Square"}},
    {"cityCard", lume::ui::PageCommand::ClockCityCard,
        {L"时钟·城市", L"時鐘·城市", L"Clock · City"}},
    {"flip", lume::ui::PageCommand::ClockFlip,
        {L"时钟·翻页", L"時鐘·翻頁", L"Clock · Flip"}},
    {"gradient", lume::ui::PageCommand::ClockGradient,
        {L"时钟·光影", L"時鐘·光影", L"Clock · Gradient"}},
    {"dayProgress", lume::ui::PageCommand::ClockDayProgress,
        {L"时钟·今日进度", L"時鐘·今日進度", L"Clock · Day progress"}},
    {"stacked", lume::ui::PageCommand::ClockStacked,
        {L"时钟·双行", L"時鐘·雙行", L"Clock · Stacked"}},
    {"orbit", lume::ui::PageCommand::ClockOrbit,
        {L"时钟·环形", L"時鐘·環形", L"Clock · Orbit"}},
    {"weatherDial", lume::ui::PageCommand::ClockWeatherDial,
        {L"时钟·天气", L"時鐘·天氣", L"Clock · Weather"}},
};

struct MaterialOption {
    int value;
    lume::ui::PageCommand command;
    Text label;
};

constexpr MaterialOption Materials[]{
    {lume::clock::kMaterialNone, lume::ui::PageCommand::ClockMaterialNone, None},
    {lume::clock::kMaterialSolid, lume::ui::PageCommand::ClockMaterialSolid, {L"普通",L"一般",L"Solid"}},
    {lume::clock::kMaterialLiquid, lume::ui::PageCommand::ClockMaterialLiquid, Liquid},
    {lume::clock::kMaterialFrosted, lume::ui::PageCommand::ClockMaterialFrosted, Frosted},
};

std::wstring Percent(int value) {
    return std::to_wstring(value) + L"%";
}

std::wstring Dips(int value) {
    return std::to_wstring(value) + L" DIP";
}

std::vector<std::wstring> InstanceNames(std::size_t count, std::string_view language) {
    std::vector<std::wstring> names;
    names.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (language == "en") {
            names.push_back(L"Widget " + std::to_wstring(index + 1));
        } else if (language == "zh-TW") {
            names.push_back(L"元件" + std::to_wstring(index + 1));
        } else {
            names.push_back(L"组件" + std::to_wstring(index + 1));
        }
    }
    return names;
}
}  // namespace

bool TimeWidgetPage::Apply(lume::ui::PageCommand command) {
    const bool ok = controller_.BlockedStyle(command) || controller_.Apply(command);
    SetError(!ok);
    if (ok) RebuildAfterCommit();
    return ok;
}

bool TimeWidgetPage::SelectInstance(int oneBasedIndex) {
    const bool ok = controller_.SelectInstance(oneBasedIndex);
    SetError(!ok);
    if (ok) RebuildAfterCommit();
    return ok;
}

labels::Text TimeWidgetPage::Error() const {
    const auto& error = controller_.Error();
    if (error == "load") return LoadError;
    if (error == "runtime") return RuntimeError;
    if (error == "rollback") return RollbackError;
    if (!error.empty()) return labels::SettingsSaveFailed;
    if (!controller_.Ready()) return LoadError;
    if (*rows_.Error().simplified) return labels::SettingsSaveFailed;
    return SettingsPage::Error();
}

void TimeWidgetPage::Build() {
    const auto tr = [this](Text text) { return text.For(language_); };
    if (!controller_.Ready()) return;

    const auto& settings = controller_.Settings();
    const auto& appearance = settings.Active();
    const auto style = lume::clock::ParseStyle(settings.style);
    const auto count = controller_.InstanceCount();
    if (count > 1) {
        rows_.Group(Instances);
        const auto selected = controller_.SelectedInstance();
        rows_.Choice(Instances, InstanceNames(count, language_),
            static_cast<int>(std::clamp<std::size_t>(selected > 0 ? selected - 1 : 0, 0, count - 1)),
            [this](int index) { return SelectInstance(index + 1); });
    }

    rows_.Group(Appearance, [this] { return Apply(lume::ui::PageCommand::ClockResetAppearance); });
    std::vector<std::wstring> styleNames;
    int selectedStyle = 0;
    for (std::size_t index = 0; index < std::size(Styles); ++index) {
        styleNames.emplace_back(Styles[index].label.For(language_));
        if (shell::MemberClockStyle(static_cast<int>(clock::ParseStyle(Styles[index].value))))
            styleNames.back() += L"  VIP";
        if (settings.style == Styles[index].value) selectedStyle = static_cast<int>(index);
    }
    rows_.Choice(Style, std::move(styleNames), selectedStyle, [this](int index) {
        if (index < 0 || index >= static_cast<int>(std::size(Styles))) return false;
        return Apply(Styles[index].command);
    });

    std::vector<std::wstring> materialNames;
    int selectedMaterial = 0;
    for (std::size_t index = 0; index < std::size(Materials); ++index) {
        materialNames.emplace_back(Materials[index].label.For(language_));
        if (appearance.material == Materials[index].value) selectedMaterial = static_cast<int>(index);
    }
    rows_.Choice(Material, std::move(materialNames), selectedMaterial, [this](int index) {
        if (index < 0 || index >= static_cast<int>(std::size(Materials))) return false;
        return Apply(Materials[index].command);
    });

    const int scale = lume::clock::CurrentScalePercent(appearance, style);
    rows_.Slider(Size, labels::Empty, labels::Empty, lume::clock::kMinScalePercent, 300, 10, scale,
        [this](int value) {
            const auto command = static_cast<int>(lume::ui::PageCommand::ClockScaleFirst) +
                value - lume::clock::kMinScalePercent;
            return Apply(static_cast<lume::ui::PageCommand>(command));
        }, Percent);
    if(style==clock::Style::Flip) {
        using C=ui::PageCommand;
        rows_.Switch({L"显示日期",L"顯示日期",L"Show date"},appearance.showDate,
            [this](int on){return Apply(on?C::ClockDateOn:C::ClockDateOff);});
        rows_.Choice({L"时间格式",L"時間格式",L"Time format"},
            {tr({L"12 小时制",L"12 小時制",L"12-hour"}),tr({L"24 小时制",L"24 小時制",L"24-hour"})},
            appearance.twelveHour?0:1,[this](int index){return Apply(index?C::Clock24Hour:C::Clock12Hour);});
        rows_.Switch({L"翻页动画",L"翻頁動畫",L"Flip animation"},appearance.animateFlip,
            [this](int on){return Apply(on?C::ClockFlipOn:C::ClockFlipOff);});
        rows_.Switch({L"显示网格线",L"顯示網格線",L"Show grid"},appearance.grid,
            [this](int on){return Apply(on?C::ClockGridOn:C::ClockGridOff);});
        rows_.Action({L"强调色",L"強調色",L"Accent color"},[this](int){return Apply(C::ClockAccent);});
    }
    if(style==clock::Style::DayProgress||style==clock::Style::Orbit)
        rows_.Action({L"强调色",L"強調色",L"Accent color"},[this](int){return Apply(ui::PageCommand::ClockAccent);});
    rows_.Action(style==clock::Style::Flip?Text{L"基础色",L"基礎色",L"Base color"}:Color,
        [this](int) { return Apply(lume::ui::PageCommand::ClockColor); });
    if(appearance.material==clock::kMaterialSolid)
        rows_.Action({L"背景基础色",L"背景基礎色",L"Background color"},
            [this](int){return Apply(ui::PageCommand::ClockPanelColor);});

    rows_.Group(Position, [this] { return Apply(lume::ui::PageCommand::ClockResetPosition); });
    rows_.Choice(Position, {tr(Custom), tr(Center), tr(CenterHorizontal)},
        static_cast<int>(appearance.positionMode), [this](int index) {
            using Mode = lume::clock::PositionMode;
            switch (static_cast<Mode>(index)) {
            case Mode::Custom: return Apply(lume::ui::PageCommand::ClockPosition);
            case Mode::Center: return Apply(lume::ui::PageCommand::ClockCenter);
            case Mode::Horizontal: return Apply(lume::ui::PageCommand::ClockCenterHorizontal);
            }
            return false;
        });

    const auto scope = controller_.SelectedGlassScope();
    rows_.Group(Shape, [this, scope] {
        const bool ok = materials_.SaveCornerRadius(scope, std::nullopt);
        SetError(!ok);
        return ok;
    });
    rows_.Slider(Shape, labels::Empty, labels::Empty, 0, 48, 1,
        static_cast<int>(std::lround(materials_.CornerRadius(scope, lume::clock::kDefaultCornerRadius))),
        [this, scope](int value) {
            const bool ok = materials_.SaveCornerRadius(scope, static_cast<float>(value));
            SetError(!ok);
            if (ok) RebuildAfterCommit();
            return ok;
        }, Dips);

    if (!controller_.Running()) {
        rows_.Group(labels::Empty);
        rows_.Action(AddToDesktop, [this](int) { return Apply(lume::ui::PageCommand::ClockEnable); });
    }
}

}  // namespace lume::remake
