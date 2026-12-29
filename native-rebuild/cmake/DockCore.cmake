include_guard(GLOBAL)

add_library(lume-dock-core STATIC core/dock/dock_model.cpp core/organizer/organizer_model.cpp)
target_include_directories(lume-dock-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(lume-dock-core PUBLIC cxx_std_17)
target_link_libraries(lume-dock-core PUBLIC lume-widget-core)
lume_enable_native_warnings(lume-dock-core)
