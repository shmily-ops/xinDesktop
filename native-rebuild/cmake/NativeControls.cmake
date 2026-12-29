include_guard(GLOBAL)

add_library(lume-window-surface STATIC platform/windows/rounded_window_surface.cpp)
target_include_directories(lume-window-surface PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-window-surface PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(lume-window-surface PRIVATE dwmapi comctl32 user32 gdi32)
lume_enable_native_warnings(lume-window-surface)

target_sources(lume-widget-ui PRIVATE
  platform/windows/widget_ui/direct_write_edit.cpp
  platform/windows/widget_ui/direct_write_tooltip.cpp
  platform/windows/widget_ui/LumeWidgetColorPicker.cpp
  platform/windows/widget_ui/LumeWidgetPositionEditor.cpp)
target_link_libraries(lume-widget-ui PRIVATE lume-window-surface)

add_library(lume-calendar-settings STATIC core/calendar/calendar_settings.cpp)
target_include_directories(lume-calendar-settings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(lume-calendar-settings PUBLIC cxx_std_17)
lume_enable_native_warnings(lume-calendar-settings)

# Shared HWND input and material surfaces, including the control center's Wi-Fi dialog.
add_library(lume-native-dialogs STATIC platform/windows/calendar/calendar_todo_ui.cpp)
target_include_directories(lume-native-dialogs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-native-dialogs PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-native-dialogs PUBLIC lume-calendar-settings
  PRIVATE lume-widget-ui lume-widget-material lume-window-surface
  gdiplus user32 gdi32 comctl32 imm32 dwmapi)
lume_enable_native_warnings(lume-native-dialogs)

add_library(lume-shell-actions STATIC platform/windows/organizer/organizer_text.cpp
  platform/windows/organizer/desktop_application_open.cpp)
target_include_directories(lume-shell-actions PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-shell-actions PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-shell-actions PUBLIC lume-file-shelf
  PRIVATE lume-widget-platform normaliz shell32 ole32 oleaut32 advapi32 uuid)
lume_enable_native_warnings(lume-shell-actions)
