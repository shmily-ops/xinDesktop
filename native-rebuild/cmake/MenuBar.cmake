include_guard(GLOBAL)
# Only the preference codec is needed by upgrade_profile; the Menu Bar runtime
# and its settings page are not wired into ice and are excluded from the build.
add_library(lume-menu-bar-core STATIC core/menu_bar/menu_bar.cpp)
target_include_directories(lume-menu-bar-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(lume-menu-bar-core PUBLIC cxx_std_17)
lume_enable_native_warnings(lume-menu-bar-core)
if(BUILD_TESTING)
  add_executable(lume-menu-bar-preferences-test tests/unit/menu_bar_preferences_test.cpp)
  target_link_libraries(lume-menu-bar-preferences-test PRIVATE lume-menu-bar-core)
  lume_enable_native_warnings(lume-menu-bar-preferences-test)
  add_test(NAME lume-menu-bar-preferences COMMAND lume-menu-bar-preferences-test)
  set_tests_properties(lume-menu-bar-preferences PROPERTIES TIMEOUT 10 LABELS "isolated;menu-bar")
endif()