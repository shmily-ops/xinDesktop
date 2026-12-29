#pragma once
#include <windows.h>
#include <cstring>

namespace lume::platform::windows::window_composition {
// Optional Win32 composition attribute ABI, shared with the classic taskbar.
// Successful application reports acceptance only. Visible blur needs a
// compositor-level comparison against controlled background content.
struct Accent { DWORD state, flags, color, animation; };
struct Attribute { int attribute; void* data; SIZE_T bytes; };
using Function = BOOL (WINAPI*)(HWND, Attribute*);
inline Function Resolve(const char* name) {
    const auto module = GetModuleHandleW(L"user32.dll");
    const auto address = module ? GetProcAddress(module, name) : nullptr;
    Function result = nullptr;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}
inline Function Getter() { static const auto value = Resolve("GetWindowCompositionAttribute"); return value; }
inline Function Setter() { static const auto value = Resolve("SetWindowCompositionAttribute"); return value; }
inline bool ReadAccent(HWND window, Accent& accent) {
    const auto get = Getter();
    if (!get) { SetLastError(ERROR_PROC_NOT_FOUND); return false; }
    Attribute attribute{19, &accent, sizeof(accent)};
    return get(window, &attribute) != FALSE;
}
inline bool WriteAccent(HWND window, const Accent& value) {
    const auto set = Setter();
    if (!set) { SetLastError(ERROR_PROC_NOT_FOUND); return false; }
    auto accent = value;
    Attribute attribute{19, &accent, sizeof(accent)};
    return set(window, &attribute) != FALSE;
}
}
