include_guard(GLOBAL)

# The settings-only preset avoids the old shell and WebView stack. Bring only
# the original time controller, persistence codec and native window runtime.
if(TARGET lume-core)
  set(LUME_TIME_WIDGET_CORE_TARGET lume-core)
else()
  add_library(lume-settings-time-widget-core STATIC
    core/clock/clock_controller.cpp
    core/settings/config_migrator.cpp
    core/settings/json_settings_codec.cpp
    core/settings/settings_store.cpp
    core/ui/clock_page_state.cpp
    core/widget/widget_registry.cpp
    core/widget/widget_service.cpp)
  target_include_directories(lume-settings-time-widget-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_features(lume-settings-time-widget-core PUBLIC cxx_std_17)
  target_link_libraries(lume-settings-time-widget-core PUBLIC lume-widget-core)
  lume_enable_native_warnings(lume-settings-time-widget-core)
  set(LUME_TIME_WIDGET_CORE_TARGET lume-settings-time-widget-core)
endif()

if(NOT TARGET lume-native-clock)
  add_library(lume-native-clock STATIC
    platform/windows/clock/clock_renderer.cpp
    platform/windows/clock/clock_card_styles.cpp
    platform/windows/clock/native_clock_window.cpp
    platform/windows/clock_runtime.cpp)
  target_include_directories(lume-native-clock PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(lume-native-clock PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  target_link_libraries(lume-native-clock PUBLIC lume-widget-material
    PRIVATE ${LUME_TIME_WIDGET_CORE_TARGET} lume-widget-ui d2d1 dwrite windowscodecs ole32 gdiplus
      user32 gdi32 uuid shell32 dwmapi)
  lume_enable_native_warnings(lume-native-clock)
endif()

add_library(lume-settings-time-widget STATIC
  apps/settings-shell/widgets/time_widget_controller.cpp)
target_include_directories(lume-settings-time-widget PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-settings-time-widget PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-settings-time-widget PUBLIC ${LUME_TIME_WIDGET_CORE_TARGET} lume-native-clock
  PRIVATE lume-widget-platform lume-widget-ui gdiplus)
lume_enable_native_warnings(lume-settings-time-widget)
