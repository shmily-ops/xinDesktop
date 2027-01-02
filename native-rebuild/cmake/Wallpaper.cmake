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

# mpv reads protected wallpapers over a named pipe (lume:// URLs).
# It fills the plugin's API pointers when loading it; nothing links to mpv.
add_library(lume-mpv-stream SHARED platform/windows/wallpaper/lume_mpv_stream.cpp)
set_target_properties(lume-mpv-stream PROPERTIES PREFIX "" OUTPUT_NAME "lume-mpv-stream"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_include_directories(lume-mpv-stream PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/vendor/mpv-include)
target_compile_definitions(lume-mpv-stream PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

add_library(lume-wallpaper-platform STATIC
  platform/windows/mpv_process_controller.cpp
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
          "${LUME_FFMPEG_ROOT}/lib/avutil.lib" "${LUME_FFMPEG_ROOT}/lib/swscale.lib")
add_dependencies(lume-wallpaper-platform lume-mpv-stream lume-ffmpeg-runtime)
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
      wallpaper-session mpv-process-controller static-wallpaper-image weather-effect)
    string(REPLACE "-" "_" source "${suite}")
    set(target "lume-${suite}-test")
    add_executable(${target} "tests/unit/${source}_test.cpp")
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(suite STREQUAL "wallpaper-session")
      target_link_libraries(${target} PRIVATE lume-wallpaper-session)
    elseif(suite MATCHES "^(wallpaper-media-server|wallpaper-download|mpv-process-controller|static-wallpaper-image)$")
      target_link_libraries(${target} PRIVATE lume-wallpaper-platform ws2_32)
    else()
      target_link_libraries(${target} PRIVATE lume-wallpaper-core)
    endif()
    lume_enable_native_warnings(${target})
    # The full suites also exercise the desktop's retired balanced-mode API.
    # These named cases cover the current session paths and player startup.
    if(suite STREQUAL "wallpaper-session")
      foreach(check IN ITEMS download-admission download-queue catalog-refresh sign-in-frame-cleanup)
        add_test(NAME lume-wallpaper-${check} COMMAND ${target} --${check}-only)
        set_tests_properties(lume-wallpaper-${check} PROPERTIES TIMEOUT 30 LABELS "isolated;wallpaper")
      endforeach()
    elseif(suite STREQUAL "mpv-process-controller")
      add_test(NAME lume-wallpaper-startup-visibility COMMAND ${target} --startup-visibility-only)
      set_tests_properties(lume-wallpaper-startup-visibility PROPERTIES TIMEOUT 30 LABELS "isolated;wallpaper")
    else()
      add_test(NAME ${target} COMMAND ${target})
      set_tests_properties(${target} PROPERTIES TIMEOUT 60 LABELS "isolated;wallpaper")
    endif()
  endforeach()
  target_compile_definitions(lume-static-wallpaper-image-test PRIVATE UNICODE _UNICODE)
  add_dependencies(lume-wallpaper-session-test lume-mpv-process-controller-test)
  add_executable(lume-local-visibility-test tests/unit/local_wallpaper_visibility_test.cpp)
  target_include_directories(lume-local-visibility-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  lume_enable_native_warnings(lume-local-visibility-test)
  add_test(NAME lume-local-visibility COMMAND lume-local-visibility-test)
  add_test(NAME lume-wallpaper-visibility-session COMMAND lume-wallpaper-session-test --fullscreen-performance-only)
  set_tests_properties(lume-wallpaper-visibility-session PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE LABELS "isolated;wallpaper")
  if(MSVC)
    # Match the shell's Windows compatibility declaration for layered child windows.
    target_sources(lume-mpv-process-controller-test PRIVATE apps/settings-shell/memory.manifest)
    target_sources(lume-wallpaper-session-test PRIVATE apps/settings-shell/memory.manifest)
  endif()
  add_test(NAME lume-wallpaper-playlist-fade COMMAND lume-mpv-process-controller-test --playlist-fade-only)
  add_test(NAME lume-wallpaper-playlist-session COMMAND lume-wallpaper-session-test --playlist-fade-only)
  set_tests_properties(lume-wallpaper-playlist-fade lume-wallpaper-playlist-session
    PROPERTIES TIMEOUT 45 LABELS "isolated;wallpaper")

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

  # Require explicit paths to a verified player and isolated media fixtures.
  foreach(check IN ITEMS real-mpv static-playback)
    string(REPLACE "-" "_" source "${check}")
    set(target "lume-wallpaper-${check}-test")
    add_executable(${target} EXCLUDE_FROM_ALL "tests/unit/wallpaper_${source}_test.cpp")
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(${target} PRIVATE lume-wallpaper-session ws2_32)
    lume_enable_native_warnings(${target})
  endforeach()
endif()
