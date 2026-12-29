#pragma once
#include "platform/windows/lume_window_ids.h"

namespace lume::platform::windows {
// The overlay retains ownership and input until the last closing frame. The
// bars underneath it can already be fading in. Zero is a fully covered screen.
inline void NotifyOverlayBars(HMONITOR monitor = nullptr) {
    EnumThreadWindows(GetCurrentThreadId(), [](HWND bar, LPARAM monitorId) -> BOOL {
        if (lume::window_ids::IsClass(bar, lume::window_ids::MenuBarClass))
            SendMessageW(bar, lume::window_ids::MenuBarOverlayChanged, 0, monitorId);
        return TRUE;
    }, reinterpret_cast<LPARAM>(monitor));
}
inline void SetOverlayReturnOpacity(HWND window, BYTE opacity) {
    const auto monitor = static_cast<HMONITOR>(GetPropW(window, window_ids::FullscreenOverlayMonitorProp));
    if (!monitor || !opacity) return;
    if (SetPropW(window, window_ids::FullscreenOverlayReturnProp, ULongToHandle(opacity)))
        NotifyOverlayBars(monitor);
}
// UI-thread windows publish coverage before their first frame. This remains
// independent of foreground ownership and the user's external fullscreen rule.
inline bool SetFullscreenOverlay(HWND window, HMONITOR monitor) {
    if (!window) return !monitor;
    const auto previous = GetPropW(window, lume::window_ids::FullscreenOverlayMonitorProp);
    const auto reversing = RemovePropW(window, window_ids::FullscreenOverlayReturnProp);
    if (previous == monitor && !reversing) return true;
    if (monitor) {
        if (!SetPropW(window, lume::window_ids::FullscreenOverlayMonitorProp, monitor)) return false;
    } else RemovePropW(window, lume::window_ids::FullscreenOverlayMonitorProp);
    NotifyOverlayBars();
    return true;
}

inline BYTE OverlayBarOpacity(HMONITOR monitor) {
    if (!monitor) return 255;
    struct Search { HMONITOR monitor; BYTE alpha = 255; } search{monitor};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
        auto& value = *reinterpret_cast<Search*>(data);
        if (GetPropW(window, lume::window_ids::FullscreenOverlayMonitorProp) == value.monitor) {
            const auto alpha = HandleToULong(GetPropW(window, window_ids::FullscreenOverlayReturnProp));
            if (alpha < value.alpha) value.alpha = static_cast<BYTE>(alpha);
            if (!value.alpha) return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.alpha;
}
}
