#pragma once
#include "apps/settings-shell/settings_text.h"

namespace lume::remake {

enum class DesktopWidgetComponent {
    Time, Calendar, Weather, TodayTodo, Almanac, Performance,
    Music, Spectrum, Pomodoro, Moments, Countdown, Organizer
};

inline constexpr labels::Text WidgetTitle(DesktopWidgetComponent component) {
    using Widget = DesktopWidgetComponent;
    switch (component) {
    case Widget::Time: return labels::WidgetTime;
    case Widget::Calendar: return labels::WidgetCalendar;
    case Widget::Weather: return labels::WidgetWeather;
    case Widget::TodayTodo: return labels::WidgetTodayTodo;
    case Widget::Almanac: return labels::WidgetAlmanac;
    case Widget::Performance: return labels::WidgetPerformance;
    case Widget::Music: return labels::WidgetMusic;
    case Widget::Spectrum: return labels::WidgetSpectrum;
    case Widget::Pomodoro: return labels::WidgetPomodoro;
    case Widget::Moments: return labels::WidgetMoments;
    case Widget::Countdown: return labels::WidgetCountdown;
    case Widget::Organizer: return labels::WidgetOrganizer;
    }
    return labels::Empty;
}

} // namespace lume::remake
