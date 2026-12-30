#include "apps/settings-shell/material/material_page.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lume::remake {
namespace {
using labels::Text;
using Theme = lume::platform::windows::MenuStyleTheme;
constexpr Text Liquid{L"液态", L"液態", L"Liquid"};
constexpr Text Frosted{L"磨砂", L"磨砂", L"Frosted"};
constexpr Text ResetLiquid{L"恢复全部液态默认值", L"還原全部液態預設值", L"Reset all liquid settings"};
constexpr Text MenuStyleGroup{L"右键菜单样式", L"右鍵選單樣式", L"Context menu style"};
constexpr Text ThemeLabel{L"菜单样式", L"選單樣式", L"Menu style"};
constexpr Text ContentLabel{L"菜单内容", L"選單內容", L"Menu content"};
constexpr Text EndTaskAccent{L"「结束任务」用红色强调", L"「結束工作」用紅色強調", L"Highlight End task in red"};
constexpr Text CornerLabel{L"圆角", L"圓角", L"Corner radius"};
constexpr Text BlurLabel{L"模糊", L"模糊", L"Blur"};
constexpr Text OpacityLabel{L"不透明", L"不透明", L"Opacity"};
constexpr Text Themes[] = {
    {L"深色液态玻璃（推荐）", L"深色液態玻璃（推薦）", L"Dark liquid glass (recommended)"},
    {L"深色磨砂玻璃", L"深色磨砂玻璃", L"Dark frosted glass"},
    {L"纯黑半透", L"純黑半透", L"Near-black translucent"},
    {L"浅紫灰（当前官方）", L"淺紫灰（當前官方）", L"Lavender grey (official)"}};
constexpr Text Contents[] = {
    {L"应用图标（统一应用菜单）", L"應用圖示（統一套用選單）", L"App icons (unified app menu)"},
    {L"应用图标（完整文件操作）", L"應用圖示（完整檔案操作）", L"App icons (full file verbs)"}};

std::wstring PixelReadout(int value) { return std::to_wstring(value) + L"px"; }
std::wstring PercentReadout(int value) { return std::to_wstring(value) + L"%"; }
}

void MaterialPage::Build() {
    if (!settings_.Available()) rows_.SetError(true);
    const bool frosted = kind_ == MaterialKind::Frosted;
    rows_.Group({L"全局材质", L"全域材質", L"Global materials"}, [this] {
        kind_ = MaterialKind::Liquid;
        return true;
    });
    rows_.Choice({L"调整材质", L"調整材質", L"Material to edit"},
        {Liquid.For(language_), Frosted.For(language_)}, frosted ? 1 : 0, [this](int index) {
            // Only select the profile to edit. Each component chooses what to render.
            kind_ = index ? MaterialKind::Frosted : MaterialKind::Liquid;
            RebuildAfterCommit();
            return true;
        });
    if (!frosted) {
        rows_.Action(ResetLiquid, [this](int) {
            if (!settings_.Reset(MaterialKind::Liquid)) return false;
            RebuildAfterCommit();
            return true;
        });
    }

    // Integer slider ticks preserve the original controls' decimal steps.
    using S = LumeStudioSettings;
    const auto group = [this](Text title, MaterialGroup section) {
        rows_.Group(title, [this, section] { return settings_.ResetGroup(section); });
    };
    const auto number = [this](Text label, float S::*field, double low, double high, int decimals) {
        constexpr int powers[]{1, 10, 100, 1000};
        const int scale = powers[decimals];
        const auto ticks = [scale](double x) { return static_cast<int>(std::lround(x * scale)); };
        const auto edited = [this, field, scale](int value) {
            auto next = settings_.Values();
            next.*field = static_cast<float>(value) / static_cast<float>(scale);
            return next;
        };
        rows_.Number(label, ticks(low), ticks(high), ticks(settings_.Values().*field), decimals,
            [this, edited](int value) { return settings_.Save(edited(value)); },
            [this, edited](int value) { settings_.Preview(edited(value)); });
    };
    if (frosted) {
        group({L"磨砂玻璃", L"磨砂玻璃", L"Frosted glass"}, MaterialGroup::Frosted);
        number({L"取色强度", L"取色強度", L"Color pickup"}, &S::frostTint, 0, 100, 0);
        number({L"模糊", L"模糊", L"Blur"}, &S::frostBlur, 0, 100, 0);
        number({L"亮度", L"亮度", L"Brightness"}, &S::frostBrightness, 0, 100, 0);
        MenuStyleRows();
        return;
    }

    group({L"玻璃材质", L"玻璃材質", L"Glass material"}, MaterialGroup::Glass);
    number({L"折射厚度", L"折射厚度", L"Thickness"}, &S::refThickness, 1, 80, 2);
    number({L"背景距离", L"背景距離", L"Backdrop gap"}, &S::refDistance, 0, 0.2, 3);
    number({L"折射系数", L"折射係數", L"Refractive index"}, &S::refFactor, 1, 4, 2);
    number({L"色散增益", L"色散增益", L"Dispersion"}, &S::refDispersion, 0, 50, 2);
    number({L"模糊半径", L"模糊半徑", L"Blur radius"}, &S::blurRadius, 1, 200, 0);

    group({L"光照", L"光照", L"Lighting"}, MaterialGroup::Lighting);
    number({L"光照角度", L"光照角度", L"Light angle"}, &S::glareAngle, -180, 180, 2);
    number({L"高光强度", L"高光強度", L"Highlight intensity"}, &S::glareFactor, 0, 120, 2);
    number({L"高光范围", L"高光範圍", L"Highlight range"}, &S::glareRange, 0, 100, 2);
    number({L"高光硬度", L"高光硬度", L"Highlight hardness"}, &S::glareHardness, 0, 100, 2);
    number({L"高光聚拢度", L"高光聚攏度", L"Highlight focus"}, &S::glareConvergence, 0, 100, 2);
    number({L"高光对侧强度", L"高光對側強度", L"Opposite highlight"}, &S::glareOppositeFactor, 0, 100, 2);

    group({L"反射", L"反射", L"Reflection"}, MaterialGroup::Reflection);
    number({L"菲涅尔强度", L"菲涅爾強度", L"Fresnel intensity"}, &S::fresnelFactor, 0, 100, 2);
    number({L"菲涅尔范围", L"菲涅爾範圍", L"Fresnel range"}, &S::fresnelRange, 0, 100, 2);
    number({L"菲涅尔硬度", L"菲涅爾硬度", L"Fresnel hardness"}, &S::fresnelHardness, 0, 100, 2);

    group({L"暗边", L"暗邊", L"Dark edge"}, MaterialGroup::DarkEdge);
    number({L"强度 (%)", L"強度 (%)", L"Intensity (%)"}, &S::darkEdgeFactor, 0, 100, 0);
    number({L"宽度 (px)", L"寬度 (px)", L"Width (px)"}, &S::darkEdgeWidth, 0, 10, 1);
    number({L"截止范围 (%)", L"截止範圍 (%)", L"Coverage (%)"}, &S::darkEdgeRange, 0, 100, 0);
    number({L"渐隐比例 (%)", L"漸隱比例 (%)", L"Fade (%)"}, &S::darkEdgeFade, 0, 100, 0);
    number({L"边宽柔化 (px)", L"邊寬柔化 (px)", L"Softness (px)"}, &S::darkEdgeSoftness, 0, 5, 1);
    number({L"受光权重 (%)", L"受光權重 (%)", L"Light mix (%)"}, &S::darkEdgeLighting, 0, 100, 0);

    group({L"阴影", L"陰影", L"Shadow"}, MaterialGroup::Shadow);
    number({L"阴影强度", L"陰影強度", L"Shadow intensity"}, &S::shadowFactor, 0, 100, 2);
    number({L"阴影扩散", L"陰影擴散", L"Shadow spread"}, &S::shadowExpand, 2, 100, 2);
    number({L"阴影位置 X", L"陰影位置 X", L"Shadow offset X"}, &S::shadowX, -20, 20, 1);
    number({L"阴影位置 Y", L"陰影位置 Y", L"Shadow offset Y"}, &S::shadowY, -20, 20, 1);
    MenuStyleRows();
}

// The menu style is stored in its own profile and read again on every right
// click, so a commit here takes effect without restarting the Dock or the
// isolated LumeIconHost process.
void MaterialPage::MenuStyleRows() {
    if (!menuStyle_.Available()) rows_.SetError(true);
    const auto value = menuStyle_.Values();
    rows_.Group(MenuStyleGroup, [this] { return menuStyle_.Save(lume::platform::windows::DefaultMenuStyle); });
    std::vector<std::wstring> themes;
    for (const auto& theme : Themes) themes.emplace_back(theme.For(language_));
    rows_.Choice(ThemeLabel, std::move(themes), static_cast<int>(value.theme), [this](int index) {
        auto next = menuStyle_.Values();
        next.theme = static_cast<std::uint32_t>(std::clamp(index, 0,
            static_cast<int>(Theme::Last)));
        return menuStyle_.Save(next);
    });
    std::vector<std::wstring> contents;
    for (const auto& content : Contents) contents.emplace_back(content.For(language_));
    rows_.Choice(ContentLabel, std::move(contents), value.streamline ? 0 : 1, [this](int index) {
        auto next = menuStyle_.Values();
        next.streamline = index == 0 ? 1u : 0u;
        return menuStyle_.Save(next);
    });
    rows_.Switch(EndTaskAccent, value.endTaskAccent != 0, [this](int on) {
        auto next = menuStyle_.Values();
        next.endTaskAccent = on ? 1u : 0u;
        return menuStyle_.Save(next);
    });
    rows_.Slider(CornerLabel, labels::Empty, labels::Empty, 0, 28, 1,
        static_cast<int>(value.corner), [this](int amount) {
            auto next = menuStyle_.Values();
            next.corner = static_cast<std::uint32_t>(amount);
            return menuStyle_.Save(next);
        }, PixelReadout);
    rows_.Slider(BlurLabel, labels::Empty, labels::Empty, 0, 60, 1,
        static_cast<int>(value.blur), [this](int amount) {
            auto next = menuStyle_.Values();
            next.blur = static_cast<std::uint32_t>(amount);
            return menuStyle_.Save(next);
        }, PixelReadout);
    rows_.Slider(OpacityLabel, labels::Empty, labels::Empty, 30, 100, 1,
        static_cast<int>(value.opacity), [this](int amount) {
            auto next = menuStyle_.Values();
            next.opacity = static_cast<std::uint32_t>(amount);
            return menuStyle_.Save(next);
        }, PercentReadout);
}

}  // namespace lume::remake
