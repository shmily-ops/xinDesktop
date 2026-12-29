#pragma once
#include "apps/settings-shell/widgets/desktop_widget_component.h"
#include <filesystem>
#include <set>
#include <string>

namespace lume::remake {
struct WidgetFile {
    DesktopWidgetComponent component;
    const char* filename;
    const char* extra = nullptr;
};

inline constexpr WidgetFile WidgetFiles[]{
    {DesktopWidgetComponent::Calendar, "calendar-preferences.json"},
    {DesktopWidgetComponent::Weather, "weather-preferences.json"},
    {DesktopWidgetComponent::TodayTodo, "today-todo-preferences.json"},
    {DesktopWidgetComponent::Almanac, "almanac-preferences.json"},
    {DesktopWidgetComponent::Performance, "performance-preferences.json", ".look"},
    {DesktopWidgetComponent::Music, "music-widget.json"},
    {DesktopWidgetComponent::Spectrum, "spectrum-preferences.json"},
    {DesktopWidgetComponent::Pomodoro, "pomodoro-preferences.json", ".timer"},
    {DesktopWidgetComponent::Moments, "moments-preferences.json", ".media"},
    {DesktopWidgetComponent::Countdown, "countdown-preferences.json", ".event"},
    {DesktopWidgetComponent::Organizer, "organizer-preferences.json"},
};

// Only organizer content and the local task database cross the version boundary.
// An unavailable legacy profile must not create a writable empty replacement.
bool InitializeWidgetStore(const std::filesystem::path& directory, const std::filesystem::path& legacy,
                           std::set<DesktopWidgetComponent>* deferred = nullptr,
                           bool legacyUnavailable = false, bool* todosUnavailable = nullptr);
} // namespace lume::remake
