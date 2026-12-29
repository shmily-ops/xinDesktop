include_guard(GLOBAL)

add_subdirectory(core/taskbar)
add_subdirectory(platform/windows/taskbar)
add_library(lume-taskbar-session STATIC apps/shell/taskbar_session.cpp)
target_include_directories(lume-taskbar-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-taskbar-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-taskbar-session PUBLIC lume-taskbar-windows)
lume_enable_native_warnings(lume-taskbar-session)
