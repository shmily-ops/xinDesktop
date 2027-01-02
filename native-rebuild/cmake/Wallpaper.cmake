include_guard(GLOBAL)

# Both hosts use the same catalogue, storage and playback implementation. The
# standalone settings shell must not depend on WebView2 or the desktop manager.
add_library(lume-wallpaper-core STATIC
  core/wallpaper/wallpaper_service.cpp
  core/wallpaper/playback_preferences.cpp
  core/wallpaper/weather_effect.cpp
  core/wallpaper/catalog.cpp
  core/wallpaper/library.cpp
  core/wallpaper/favorites.cpp
  core/ui/wallpaper_page_protocol.cpp)
target_include_directories(lume-wallpaper-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(lume-wallpaper-core PUBLIC cxx_std_17)
lume_enable_native_warnings(lume-wallpaper-core)

add_library(lume-wallpaper-platform STATIC
  platform/windows/wallpaper/display.cpp
  platform/windows/ffmpeg_wallpaper_controller.cpp
  platform/windows/wallpaper/ffmpeg_video_player.cpp
  platform/windows/wallpaper/media_server.cpp
  platform/windows/wallpaper/system_wallpaper.cpp
  platform/windows/wallpaper/weather_effect_renderer.cpp
  platform/windows/wallpaper/download.cpp)
target_compile_definitions(lume-wallpaper-platform PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
# FFmpeg shared development package (headers + import libraries + DLLs),
# staged by CI at build-artifacts/native-rebuild/ffmpeg-dev.
set(LUME_FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../build-artifacts/native-rebuild/ffmpeg-dev" CACHE PATH
  "FFmpeg shared development package root (include/, lib/, bin/)")
if(NOT EXISTS "${LUME_FFMPEG_ROOT}/lib/avcodec.lib" OR NOT EXISTS "${LUME_FFMPEG_ROOT}/include/libavcodec/avcodec.h")
  message(FATAL_ERROR "FFmpeg development package not found at ${LUME_FFMPEG_ROOT}; run the FFmpeg staging step first")
endif()
target_include_directories(lume-wallpaper-platform SYSTEM PRIVATE "${LUME_FFMPEG_ROOT}/include")
file(GLOB LUME_FFMPEG_DLLS "${LUME_FFMPEG_ROOT}/bin/*.dll")
add_custom_target(lume-ffmpeg-runtime ALL
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${LUME_FFMPEG_DLLS} "${CMAKE_BINARY_DIR}"
  COMMENT "Copying FFmpeg runtime DLLs beside IceShell")
target_link_libraries(lume-wallpaper-platform PUBLIC lume-wallpaper-core lume-widget-platform lume-wallpaper-static-image
  PRIVATE user32 gdi32 ws2_32 bcrypt crypt32 winhttp dwmapi ole32 advapi32 uuid shell32
          d3d11 dxgi dcomp d3dcompiler
          "${LUME_FFMPEG_ROOT}/lib/avcodec.lib" "${LUME_FFMPEG_ROOT}/lib/avformat.lib"
          "${LUME_FFMPEG_ROOT}/lib/avutil.lib" "${LUME_FFMPEG_ROOT}/lib/swscale.lib"
          "${LUME_FFMPEG_ROOT}/lib/swresample.lib")
if(MSVC)
  # Keep FFmpeg out of the process while no video wallpaper is playing.
  foreach(dll IN ITEMS avcodec-63.dll avformat-63.dll avutil-61.dll swscale-10.dll swresample-7.dll)
    target_link_options(lume-wallpaper-platform INTERFACE "/DELAYLOAD:${dll}")
  endforeach()
  # /DELAY:UNLOAD lets the player unload the modules after the last video stops;
  # /IGNORE:4199 avoids warnings for test binaries that do not import FFmpeg.
  target_link_options(lume-wallpaper-platform INTERFACE "/DELAY:UNLOAD" "/IGNORE:4199")
  target_link_libraries(lume-wallpaper-platform PUBLIC delayimp)
endif()
add_dependencies(lume-wallpaper-platform lume-ffmpeg-runtime)
lume_enable_native_warnings(lume-wallpaper-platform)

add_library(lume-wallpaper-thumbnails STATIC platform/windows/wallpaper/thumbnail_loader.cpp)
target_compile_definitions(lume-wallpaper-thumbnails PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-wallpaper-thumbnails PUBLIC lume-wallpaper-platform
  PRIVATE shell32 ole32 gdi32 windowscodecs uuid)
lume_enable_native_warnings(lume-wallpaper-thumbnails)

add_library(lume-wallpaper-diagnostics STATIC
  apps/shell/wallpaper_resource_monitor.cpp apps/shell/wallpaper_resource_history.cpp
  platform/windows/wallpaper_resource_sampler.cpp)
target_include_directories(lume-wallpaper-diagnostics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lume-wallpaper-diagnostics PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-wallpaper-diagnostics PRIVATE pdh psapi)
lume_enable_native_warnings(lume-wallpaper-diagnostics)

add_library(lume-wallpaper-session STATIC apps/shell/wallpaper_session.cpp)
target_compile_definitions(lume-wallpaper-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-wallpaper-session PUBLIC lume-wallpaper-platform lume-wallpaper-diagnostics
  PRIVATE lume-widget-material ole32 shell32 wtsapi32 dwmapi winhttp bcrypt crypt32)
lume_enable_native_warnings(lume-wallpaper-session)

# The full host registers these fixtures in tests/unit, which depends on the
# legacy desktop. Reuse the same tests against just the shared native modules.
if(BUILD_TESTING AND LUME_BUILD_SETTINGS_SHELL_ONLY)
  foreach(suite IN ITEMS wallpaper-catalog-library wallpaper-preferences wallpaper-favorites
      wallpaper-service wallpaper-page-protocol wallpaper-media-server wallpaper-download
      static-wallpaper-image weather-effect)
    string(REPLACE "-" "_" source "${suite}")
    set(target "lume-${suite}-test")
    add_executable(${target} "tests/unit/${source}_test.cpp")
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(suite MATCHES "^(wallpaper-media-server|wallpaper-download|static-wallpaper-image)$")
      target_link_libraries(${target} PRIVATE lume-wallpaper-platform ws2_32)
    else()
      target_link_libraries(${target} PRIVATE lume-wallpaper-core)
    endif()
    lume_enable_native_warnings(${target})
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES TIMEOUT 60 LABELS "isolated;wallpaper")
  endforeach()
  target_compile_definitions(lume-static-wallpaper-image-test PRIVATE UNICODE _UNICODE)
  add_executable(lume-ffmpeg-runtime-test tests/unit/ffmpeg_runtime_test.cpp)
  target_link_libraries(lume-ffmpeg-runtime-test PRIVATE lume-wallpaper-platform)
  target_compile_definitions(lume-ffmpeg-runtime-test PRIVATE UNICODE _UNICODE)
  lume_enable_native_warnings(lume-ffmpeg-runtime-test)
  add_test(NAME lume-ffmpeg-runtime-test COMMAND lume-ffmpeg-runtime-test)
  set_tests_properties(lume-ffmpeg-runtime-test PROPERTIES TIMEOUT 30 LABELS "isolated;wallpaper")
  add_executable(lume-local-visibility-test tests/unit/local_wallpaper_visibility_test.cpp)
  target_include_directories(lume-local-visibility-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  lume_enable_native_warnings(lume-local-visibility-test)
  add_test(NAME lume-local-visibility COMMAND lume-local-visibility-test)

  add_executable(lume-remake-wallpaper-test tests/unit/remake_wallpaper_controller_test.cpp)
  target_link_libraries(lume-remake-wallpaper-test PRIVATE lume-settings-wallpaper)
  lume_enable_native_warnings(lume-remake-wallpaper-test)
  add_test(NAME lume-remake-wallpaper COMMAND lume-remake-wallpaper-test)
  add_executable(lume-wallpaper-playlist-test tests/unit/wallpaper_playlist_test.cpp)
  target_link_libraries(lume-wallpaper-playlist-test PRIVATE lume-settings-wallpaper)
  target_compile_definitions(lume-wallpaper-playlist-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  lume_enable_native_warnings(lume-wallpaper-playlist-test)
  add_test(NAME lume-wallpaper-playlist COMMAND lume-wallpaper-playlist-test)
  set_tests_properties(lume-wallpaper-playlist PROPERTIES TIMEOUT 40 LABELS "isolated;wallpaper")
  add_executable(lume-wallpaper-panel-index-test tests/unit/wallpaper_panel_index_test.cpp)
  target_link_libraries(lume-wallpaper-panel-index-test PRIVATE lume-settings-wallpaper)
  lume_enable_native_warnings(lume-wallpaper-panel-index-test)
  add_test(NAME lume-wallpaper-panel-index COMMAND lume-wallpaper-panel-index-test)
  set_tests_properties(lume-remake-wallpaper lume-wallpaper-panel-index PROPERTIES TIMEOUT 30 LABELS "isolated;wallpaper")
endif()
