include_guard(GLOBAL)

# Reuse the original desktop widget models and persistence without coupling
# the native settings shell to the desktop manager or browser runtime.
set(widget_model_sources
  core/weather/weather.cpp
  core/organizer/desktop_organization.cpp
  core/organizer/organizer_store.cpp
  core/weather/weather_codec.cpp
  core/weather/qweather.cpp
  core/weather/weather_provider.cpp
  core/weather/weather_location.cpp
  core/weather/weather_places.cpp
  core/weather/weather_preferences.cpp
  core/spectrum/spectrum.cpp
  core/reminder/reminder_ledger.cpp
  core/todo/todo_time.cpp
  core/todo/todo_model.cpp
  core/todo/todo_json_codec.cpp
  core/todo/todo_repository.cpp
  core/todo/todo_sheet.cpp
  core/calendar/calendar_model.cpp
  core/calendar/calendar_controller.cpp
  core/calendar/calendar_preferences_codec.cpp
  core/calendar/calendar_preferences_store.cpp
  core/ui/calendar_page_state.cpp)
if(LUME_BUILD_SETTINGS_SHELL_ONLY)
  add_library(lume-desktop-widget-core STATIC ${widget_model_sources})
  # The original shell keeps its existing file and menu contract. Native
  # settings accept legacy acrylic values as liquid glass on import.
  foreach(target IN ITEMS lume-widget-core lume-desktop-widget-core lume-widget-ui)
    target_compile_definitions(${target} PRIVATE LUME_NATIVE_WIDGETS_NO_ACRYLIC)
  endforeach()
  target_link_libraries(lume-desktop-widget-core PUBLIC lume-widget-core lume-dock-core lume-calendar-settings)
  lume_enable_native_warnings(lume-desktop-widget-core)
  set(widget_core lume-desktop-widget-core)
  set(widget_platform lume-widget-platform)
  target_sources(lume-widget-platform PRIVATE platform/windows/todo/windows_local_time.cpp)
  # The full desktop stages the entire ui tree. Native widgets only need
  # these data files on disk; weather icons are embedded by lume-weather-view.
  foreach(asset IN ITEMS weather/locations.json moments/cover.jpg)
    configure_file("ui/assets/${asset}" "${CMAKE_BINARY_DIR}/ui/assets/${asset}" COPYONLY)
  endforeach()
else()
  target_sources(lume-core PRIVATE ${widget_model_sources})
  set(widget_core lume-core)
  set(widget_platform lume-platform-windows)
endif()

function(lume_add_native_widget_library target)
  add_library(${target} STATIC ${ARGN})
  target_include_directories(${target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  lume_enable_native_warnings(${target})
endfunction()

lume_add_native_widget_library(lume-weather-runtime
  platform/windows/weather/weather_backend.cpp
  platform/windows/weather/weather_worker.cpp
  platform/windows/weather/weather_http.cpp
  platform/windows/weather/weather_timezone.cpp
)
target_link_libraries(lume-weather-runtime PUBLIC ${widget_core} PRIVATE winhttp runtimeobject)

lume_add_native_widget_library(lume-spectrum-runtime platform/windows/spectrum/spectrum_capture.cpp)
target_link_libraries(lume-spectrum-runtime PUBLIC ${widget_core} PRIVATE ole32)

lume_add_native_widget_library(lume-widget-window platform/windows/widget_ui/native_widget_window.cpp)
target_link_libraries(lume-widget-window PUBLIC ${widget_core} lume-widget-ui lume-widget-material PRIVATE user32 gdi32 shell32 shcore)

lume_add_native_widget_library(lume-pomodoro-view platform/windows/pomodoro/pomodoro_view.cpp)
target_link_libraries(lume-pomodoro-view PUBLIC lume-widget-window ${widget_core})

lume_add_native_widget_library(lume-moments-player platform/windows/moments/moments_player.cpp)
# Media Foundation itself is loaded at run time (see the source); only its
# interface identifiers are linked.
target_link_libraries(lume-moments-player PUBLIC lume-widget-window PRIVATE mfuuid windowscodecs ole32)

lume_add_native_widget_library(lume-countdown-view platform/windows/countdown/countdown_view.cpp)
target_link_libraries(lume-countdown-view PUBLIC lume-widget-window ${widget_core})

lume_add_native_widget_library(lume-spectrum-view platform/windows/spectrum/spectrum_view.cpp)
target_link_libraries(lume-spectrum-view PUBLIC lume-widget-ui ${widget_core})

# 样式四（薄纱丝带声波）: offline D3D11 renderer, parameters fixed in C++.
lume_add_native_widget_library(lume-spectrum-ribbon platform/windows/spectrum/ribbon_renderer.cpp)
target_link_libraries(lume-spectrum-ribbon PUBLIC lume-widget-ui ${widget_core} PRIVATE d3d11 d3dcompiler dxgi)

lume_add_native_widget_library(lume-weather-view platform/windows/weather/weather_view.cpp platform/windows/weather/weather_styles.cpp)
target_sources(lume-weather-view INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/weather/weather_assets.rc")
target_link_libraries(lume-weather-view PUBLIC lume-widget-ui ${widget_core})

lume_add_native_widget_library(lume-almanac-view platform/windows/almanac/almanac_view.cpp)
target_link_libraries(lume-almanac-view PUBLIC lume-widget-window)

lume_add_native_widget_library(lume-performance-view platform/windows/performance/performance_view.cpp)
target_link_libraries(lume-performance-view PUBLIC lume-widget-window lume-performance-runtime)

lume_add_native_widget_library(lume-organizer-view platform/windows/organizer/organizer_view.cpp)
target_link_libraries(lume-organizer-view PUBLIC lume-shell-actions ${widget_core} PRIVATE ${widget_platform} normaliz shell32 windowscodecs ole32 oleaut32 advapi32 uuid)

lume_add_native_widget_library(lume-native-calendar
  platform/windows/calendar/calendar_todo_editor.cpp
  platform/windows/calendar/calendar_todo_picker.cpp
  platform/windows/calendar/calendar_todo_draft.cpp
  platform/windows/calendar/calendar_todo_form_layout.cpp
  platform/windows/calendar/native_calendar_todos.cpp
  platform/windows/calendar/calendar_todo_view.cpp
  platform/windows/calendar/calendar_layout.cpp
  platform/windows/calendar/calendar_snap.cpp
  platform/windows/calendar/calendar_renderer.cpp
  platform/windows/calendar/calendar_month_picker.cpp
  platform/windows/calendar/native_calendar_window.cpp
  platform/windows/calendar/todo_sheet_window.cpp
  platform/windows/calendar_runtime.cpp
)
target_link_libraries(lume-native-calendar PUBLIC ${widget_core} PRIVATE lume-native-dialogs lume-widget-ui lume-widget-material lume-window-surface d2d1 dwrite windowscodecs ole32 gdiplus user32 gdi32 uuid comctl32 imm32 shcore dwmapi shell32)

lume_add_native_widget_library(lume-native-reminder
  platform/windows/reminder/reminder_attention.cpp
  platform/windows/reminder/reminder_presenter.cpp
  platform/windows/reminder/local_reminder_runtime.cpp
)
target_link_libraries(lume-native-reminder PUBLIC ${widget_core} PRIVATE lume-widget-ui gdiplus user32 gdi32 shell32)

lume_add_native_widget_library(lume-pomodoro-session apps/shell/pomodoro_session.cpp)
target_link_libraries(lume-pomodoro-session PUBLIC lume-pomodoro-view ${widget_platform})

lume_add_native_widget_library(lume-moments-session apps/shell/moments_session.cpp)
target_link_libraries(lume-moments-session PUBLIC lume-moments-player ${widget_platform} PRIVATE shell32 ole32)

lume_add_native_widget_library(lume-countdown-session apps/shell/countdown_session.cpp)
target_link_libraries(lume-countdown-session PUBLIC lume-countdown-view ${widget_platform})

lume_add_native_widget_library(lume-organizer-session apps/shell/organizer_session.cpp platform/windows/organizer/desktop_organizer_source.cpp)
target_link_libraries(lume-organizer-session PUBLIC lume-organizer-view lume-widget-window ${widget_platform} PRIVATE shell32 ole32 uuid)

lume_add_native_widget_library(lume-weather-session apps/shell/weather_session.cpp platform/windows/weather/weather_tooltip.cpp)
target_link_libraries(lume-weather-session PUBLIC lume-weather-view lume-weather-runtime lume-widget-window ${widget_platform} PRIVATE comctl32 shell32 advapi32)

lume_add_native_widget_library(lume-spectrum-session apps/shell/spectrum_session.cpp)
target_link_libraries(lume-spectrum-session PUBLIC lume-spectrum-view lume-spectrum-ribbon lume-spectrum-runtime lume-widget-window ${widget_platform} PRIVATE gdiplus)

lume_add_native_widget_library(lume-almanac-session apps/shell/almanac_session.cpp)
target_link_libraries(lume-almanac-session PUBLIC lume-almanac-view ${widget_platform})

lume_add_native_widget_library(lume-performance-session apps/shell/performance_session.cpp)
target_link_libraries(lume-performance-session PUBLIC lume-performance-view ${widget_platform})

lume_add_native_widget_library(lume-calendar-session apps/shell/calendar_session.cpp apps/shell/todo_session.cpp apps/shell/todo_board.cpp)
target_link_libraries(lume-calendar-session PUBLIC lume-native-calendar ${widget_platform} PRIVATE lume-widget-ui)

lume_add_native_widget_library(lume-today-todo-session apps/shell/today_todo_session.cpp platform/windows/today_todo/today_todo_view.cpp)
target_link_libraries(lume-today-todo-session PUBLIC lume-native-calendar lume-widget-window ${widget_platform})

# The settings host consumes artwork from the system media session. Only the
# original player can resolve local metadata and online provider cover URLs.
lume_add_native_widget_library(lume-settings-widget-runtime
  apps/shell/island_adapter.cpp apps/shell/music_desktop_session.cpp platform/windows/music_desktop_controls.cpp)
target_compile_definitions(lume-settings-widget-runtime PRIVATE LUME_SYSTEM_MEDIA_ONLY)
target_link_libraries(lume-settings-widget-runtime PUBLIC
  lume-calendar-session lume-weather-session lume-today-todo-session lume-almanac-session
  lume-performance-session lume-spectrum-session lume-pomodoro-session lume-moments-session
  lume-countdown-session lume-organizer-session lume-native-reminder lume-widget-window
  PRIVATE runtimeobject shcore crypt32 windowscodecs ole32 uuid comctl32)
