include_guard(GLOBAL)
get_filename_component(_lume_account_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# Account sign-in / membership is not wired into ice. Only the DPAPI credential
# store is kept for the upgrade-profile regression test of preserved account data.
add_library(lume-account-credentials STATIC
  "${_lume_account_root}/core/account/security.cpp"
  "${_lume_account_root}/platform/windows/account/crypto.cpp"
  "${_lume_account_root}/platform/windows/account/credentials.cpp"
)
target_include_directories(lume-account-credentials PUBLIC "${_lume_account_root}")
target_compile_features(lume-account-credentials PUBLIC cxx_std_17)
target_compile_definitions(lume-account-credentials PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(lume-account-credentials PRIVATE bcrypt crypt32)
if(MSVC)
  target_compile_options(lume-account-credentials PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(lume-account-credentials PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()