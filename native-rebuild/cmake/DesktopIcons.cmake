include_guard(GLOBAL)

add_library(lume-desktop-icons-core STATIC
  core/desktop_icons/desktop_icons_policy.cpp
  core/desktop_icons/desktop_icons_store.cpp)
target_include_directories(lume-desktop-icons-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(lume-desktop-icons-core PUBLIC cxx_std_17)
lume_enable_native_warnings(lume-desktop-icons-core)

add_library(lume-desktop-icons-windows STATIC
  platform/windows/desktop_icons/desktop_icons_port.cpp
  platform/windows/desktop_icons/desktop_icons_runtime.cpp)
target_compile_definitions(lume-desktop-icons-windows PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-desktop-icons-windows PUBLIC lume-desktop-icons-core PRIVATE user32 shell32 oleacc oleaut32 ole32 uuid)
lume_enable_native_warnings(lume-desktop-icons-windows)

add_library(lume-desktop-icons-session STATIC apps/shell/desktop_icons_session.cpp)
target_compile_definitions(lume-desktop-icons-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(lume-desktop-icons-session PUBLIC lume-desktop-icons-windows lume-widget-platform)
lume_enable_native_warnings(lume-desktop-icons-session)
