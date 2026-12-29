include_guard(GLOBAL)

# Shared, platform-independent inputs to the widget views. Neither the original
# desktop manager nor its page protocol is required by a native widget host.
add_library(lume-widget-core STATIC
  core/widget/widget_preferences.cpp
  core/widget/widget_preferences_store.cpp
  core/calendar/calendar_date.cpp
  core/calendar/lunar_calendar.cpp
  core/almanac/almanac.cpp
  core/performance/performance_metrics.cpp
  core/window/screen_fit.cpp
  core/organizer/organizer_interaction.cpp)
target_include_directories(lume-widget-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(lume-widget-core PUBLIC cxx_std_17)
lume_enable_native_warnings(lume-widget-core)
