#pragma once
#include "core/calendar/calendar_types.h"
#include "core/clock/clock_types.h"
#include <array>
#include <optional>
#include <string_view>

namespace lume::platform::windows {
// The first entries keep the indices used by existing settings and controls.
enum class IslandClockStyle {
    Simple, Progress, Digital, Date, Flip, Pixel,
    AnalogClassic, DigitalCard, AnalogMinimal, AnalogSquare, CityCard, DayProgress, Stacked, Orbit, Gradient
};
enum class IslandCalendarStyle { Default, ChineseAlmanac, Tile, Grid, Countdown, Remaining, Progress };
enum class IslandMusicStyle { Standard, Vinyl, WideVinyl };

inline constexpr std::array IslandClockStyleIds{
    "simple", "progress", "digital", "date", "flip", "pixel",
    "analogClassic", "digitalCard", "analogMinimal", "analogSquare", "cityCard", "dayProgress", "stacked", "orbit", "gradient"};
inline constexpr std::array IslandCalendarStyleIds{
    "default", "chinese-almanac", "tile", "grid", "countdown", "remaining", "progress"};
inline constexpr std::array IslandMusicStyleIds{"standard", "vinyl", "wide-vinyl"};

inline constexpr std::array IslandDesktopClocks{
    clock::Style::AnalogClassic, clock::Style::DigitalCard, clock::Style::AnalogMinimal, clock::Style::AnalogSquare,
    clock::Style::CityCard, clock::Style::DayProgress, clock::Style::Stacked, clock::Style::Orbit, clock::Style::Gradient};
inline constexpr std::array IslandDesktopCalendars{
    calendar::Theme::Tile, calendar::Theme::Grid, calendar::Theme::Countdown, calendar::Theme::Remaining, calendar::Theme::Progress};
static_assert(static_cast<std::size_t>(IslandClockStyle::AnalogClassic) + IslandDesktopClocks.size() == IslandClockStyleIds.size());
static_assert(static_cast<std::size_t>(IslandCalendarStyle::Tile) + IslandDesktopCalendars.size() == IslandCalendarStyleIds.size());

template<class Style, std::size_t N>
constexpr const char* IslandStyleId(Style style, const std::array<const char*, N>& ids) {
    const auto index = static_cast<std::size_t>(style);
    return ids[index < N ? index : 0];
}
template<class Style, std::size_t N>
constexpr std::optional<Style> ParseIslandStyle(std::string_view id, const std::array<const char*, N>& ids) {
    for (std::size_t i = 0; i < N; ++i)
        if (id == ids[i]) return static_cast<Style>(i);
    return {};
}
constexpr std::optional<clock::Style> DesktopClockStyle(IslandClockStyle style) {
    const auto index = static_cast<std::size_t>(style) - static_cast<std::size_t>(IslandClockStyle::AnalogClassic);
    return index < IslandDesktopClocks.size() ? std::optional{IslandDesktopClocks[index]} : std::nullopt;
}
constexpr std::optional<calendar::Theme> DesktopCalendarStyle(IslandCalendarStyle style) {
    const auto index = static_cast<std::size_t>(style) - static_cast<std::size_t>(IslandCalendarStyle::Tile);
    return index < IslandDesktopCalendars.size() ? std::optional{IslandDesktopCalendars[index]} : std::nullopt;
}
}
