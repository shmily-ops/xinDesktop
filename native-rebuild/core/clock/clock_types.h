#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace lume::clock {
struct Weather {
    bool available=false,failed=false,hasRange=false,isDay=true;
    int temperature=0,low=0,high=0;
    std::wstring city,condition;
};
// AnalogClassic through CityCard are square card clocks. CityCard shows the time,
// the time zone's city and the date.
// SevenSegment and Pixel are retired: their slots stay so that saved profiles
// keep their places, and a clock still set to one of them shows Simple.
enum class Style { Welfare, Mond, InsideDream, SevenSegment, Pixel, Simple, LargeDate,
                   AnalogClassic, DigitalCard, AnalogMinimal, AnalogSquare, CityCard, Flip,
                   Gradient, DayProgress, Stacked, Orbit, WeatherDial };
constexpr std::size_t kStyleCount = 18;
constexpr bool UsesWeather(Style style) { return style == Style::Gradient || style == Style::WeatherDial; }
constexpr int kMaterialNone = 0;
constexpr int kMaterialLiquid = 1;
constexpr int kMaterialFrosted = 2;
constexpr int kMaterialSolid = 4; // Slot 3 belonged to retired acrylic.
constexpr int kMinScalePercent = 40;
constexpr int kDefaultStripWidth = 400;
constexpr int kDefaultStripHeight = 190;
constexpr int kDefaultCardExtent = 190;
constexpr float kDefaultCornerRadius = 22.0f;
enum class PositionMode { Custom, Center, Horizontal };
struct Appearance {
    int x = 789;
    int y = 348;
    int scale = 100;
    int color = 0xffffff;
    int alpha = 255;
    bool customColor = false;
    bool locked = false;
    int material = kMaterialNone;
    bool legacySize = false;
    // Both zero until the user resizes a card. Explicit dimensions are in DIP.
    int width = 0;
    int height = 0;
    // Keep the resolved x/y as well as the way they were chosen.
    PositionMode positionMode = PositionMode::Custom;
    bool showDate = true, twelveHour = false, animateFlip = true, grid = true;
    int accent = 0x007aff, accentAlpha = 255;
    int panelColor = 0x2c2c2e, panelAlpha = 255;
};
constexpr int kCardMinExtent = 76;  // A legacy 152-DIP card at the minimum 50% scale.
constexpr int kCardMaxExtent = 720;
constexpr bool ValidCardExtent(int extent) { return extent >= kCardMinExtent && extent <= kCardMaxExtent; }
constexpr float DefaultCardExtent(const Appearance& appearance) {
    return (appearance.legacySize ? 152.0f : static_cast<float>(kDefaultCardExtent)) *
        (static_cast<float>(appearance.scale) / 100.0f);
}
constexpr float CardWidth(const Appearance& appearance) {
    return appearance.width ? static_cast<float>(appearance.width) : DefaultCardExtent(appearance);
}
constexpr float CardHeight(const Appearance& appearance) {
    return appearance.height ? static_cast<float>(appearance.height) : DefaultCardExtent(appearance);
}
// Create asks for another time widget; like OpenSettings it is answered by
// the widget's session, not its controller.
enum class ActionType { Enable, SelectStyle, Scale, Position, Color, Lock, Reset, Center, OpenSettings, Material, CenterHorizontal, Create, Bounds, ScaleAndPosition,
    ResetAppearance, ResetPosition, ShowDate, TwelveHour, AnimateFlip, Grid, Accent, PanelColor };
struct Action {
    ActionType type;
    int value = 0;
    int secondary = 0;
    int width = 0;
    int height = 0;
    int scale = 0;
    PositionMode positionMode = PositionMode::Custom;
};
using Profiles = std::array<Appearance, kStyleCount>;
constexpr std::size_t Index(Style style) { return static_cast<std::size_t>(style); }
constexpr bool IsCard(Style style) {
    return (style >= Style::AnalogClassic && style <= Style::CityCard) ||
        style == Style::DayProgress || style == Style::Stacked || style == Style::Orbit;
}
constexpr int CurrentScalePercent(const Appearance& appearance, Style style) {
    const bool usesLegacyDefault = appearance.legacySize &&
        (!IsCard(style) || (appearance.width == 0 && appearance.height == 0));
    return usesLegacyDefault ? ((appearance.scale * 8 + 50) / 100) * 10 : appearance.scale;
}
constexpr bool Retired(Style style) { return style == Style::SevenSegment || style == Style::Pixel; }
// The style shown for a saved one. Names still parse to their own slot: the
// settings file lists a profile under every name, retired ones included.
constexpr Style Shown(Style style) { return Retired(style) ? Style::Simple : style; }
constexpr bool ShowsSeconds(Style style) {
    return style == Style::Simple || style == Style::LargeDate || style == Style::Flip ||
        style == Style::AnalogClassic || style == Style::AnalogMinimal || style == Style::AnalogSquare ||
        style == Style::DayProgress || style == Style::Orbit || style == Style::WeatherDial;
}
constexpr bool ValidMaterial(Style style, int material) {
    return Index(style) < kStyleCount && ((material >= kMaterialNone && material <= kMaterialFrosted) || material == kMaterialSolid);
}
inline bool ValidStyle(std::string_view value) {
    return value == "welfare" || value == "mond" || value == "insideDream" || value == "sevenSegment" ||
        value == "pixel" || value == "simple" || value == "largeDate" || value == "analogClassic" ||
        value == "digitalCard" || value == "analogMinimal" || value == "analogSquare" || value == "cityCard" || value == "flip" ||
        value == "gradient" || value == "dayProgress" || value == "stacked" || value == "orbit" || value == "weatherDial";
}
inline Profiles DefaultProfiles() {
    auto result=Profiles{{{789,348,100,0xffffff,255,false,false,kMaterialFrosted}, {532,288,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,220,100,0xffffff,255,false,false,kMaterialFrosted}, {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted}, {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted}, {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted}, {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0x303035,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted},
             {660,348,100,0xffffff,255,false,false,kMaterialFrosted}}};
    result[Index(Style::DayProgress)].accent=0x009aff;
    result[Index(Style::Orbit)].accent=0x009aff;
    result[Index(Style::Flip)].panelColor=0xf2f2f7;
    return result;
}
inline Style ParseStyle(std::string_view value) {
    return value == "mond" ? Style::Mond : value == "insideDream" ? Style::InsideDream :
        value == "sevenSegment" ? Style::SevenSegment : value == "pixel" ? Style::Pixel :
        value == "simple" ? Style::Simple : value == "largeDate" ? Style::LargeDate :
        value == "analogClassic" ? Style::AnalogClassic : value == "digitalCard" ? Style::DigitalCard :
        value == "analogMinimal" ? Style::AnalogMinimal : value == "analogSquare" ? Style::AnalogSquare :
        value == "cityCard" ? Style::CityCard : value == "flip" ? Style::Flip :
        value == "gradient" ? Style::Gradient : value == "dayProgress" ? Style::DayProgress :
        value == "stacked" ? Style::Stacked : value == "orbit" ? Style::Orbit :
        value == "weatherDial" ? Style::WeatherDial : Style::Welfare;
}
inline const char* StyleName(Style style) {
    return style == Style::Mond ? "mond" : style == Style::InsideDream ? "insideDream" :
        style == Style::SevenSegment ? "sevenSegment" : style == Style::Pixel ? "pixel" :
        style == Style::Simple ? "simple" : style == Style::LargeDate ? "largeDate" :
        style == Style::AnalogClassic ? "analogClassic" : style == Style::DigitalCard ? "digitalCard" :
        style == Style::AnalogMinimal ? "analogMinimal" : style == Style::AnalogSquare ? "analogSquare" :
        style == Style::CityCard ? "cityCard" : style == Style::Flip ? "flip" :
        style == Style::Gradient ? "gradient" : style == Style::DayProgress ? "dayProgress" :
        style == Style::Stacked ? "stacked" : style == Style::Orbit ? "orbit" :
        style == Style::WeatherDial ? "weatherDial" : "welfare";
}
inline bool ValidAppearance(const Appearance& value) {
    return value.x >= -32768 && value.x <= 32767 && value.y >= -32768 && value.y <= 32767 &&
        (value.positionMode == PositionMode::Custom || value.positionMode == PositionMode::Center ||
         value.positionMode == PositionMode::Horizontal) &&
        value.scale >= kMinScalePercent && value.scale <= 300 && value.scale % 10 == 0 &&
        value.color >= 0 && value.color <= 0xffffff && value.alpha >= 0 && value.alpha <= 255 &&
        value.accent >= 0 && value.accent <= 0xffffff && value.accentAlpha >= 0 && value.accentAlpha <= 255 &&
        value.panelColor >= 0 && value.panelColor <= 0xffffff && value.panelAlpha >= 0 && value.panelAlpha <= 255 &&
        ((value.material >= kMaterialNone && value.material <= kMaterialFrosted) || value.material == kMaterialSolid) &&
        ((value.width == 0 && value.height == 0) || (ValidCardExtent(value.width) && ValidCardExtent(value.height)));
}
}  // namespace lume::clock
