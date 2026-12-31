#pragma once
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/shell_surface.h"
#include "platform/windows/widget_ui/desktop_peek.h"
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <functional>
#include <unordered_map>
#include <cwchar>
#include <vector>

namespace lume::platform::windows::window_layer {
enum class Kind { Desktop, Popup, Editor, ExplicitTool, Island };
struct Display {
    RECT bounds{};
    bool fullscreen = false;
};
struct Context {
    HWND foreground = nullptr;
    bool foreignForeground = false;
    bool allDisplays = false;
    bool exclusive = false;
    std::vector<RECT> fullscreen;
    // Every attached monitor with its own fullscreen state. Hiding and
    // restoration are decided per monitor, not as one global desktop mode.
    std::vector<Display> displays;
    bool displaysOff = false;
    // Cached with the foreground policy, independently of fullscreen hiding.
    // Used only to suspend invisible desktop content, never to hide overlays.
    RECT foregroundBounds{};
};
// Interactive session display power: off suspends all desktop rendering and
// capture until the session display turns back on. Set on the UI thread.
inline thread_local bool displaysSuspended=false;
inline bool Covers(const RECT& window, const RECT& monitor) {
    return window.left <= monitor.left && window.top <= monitor.top &&
           window.right >= monitor.right && window.bottom >= monitor.bottom;
}
inline bool Intersects(const RECT& a, const RECT& b) {
    RECT overlap{}; return IntersectRect(&overlap, &a, &b) != FALSE;
}
inline bool ShellDesktop(HWND window) {
    DWORD pid = 0, shell = 0;
    GetWindowThreadProcessId(window, &pid); GetWindowThreadProcessId(GetShellWindow(), &shell);
    wchar_t name[64]{}; GetClassNameW(window, name, 64);
    return shell && pid == shell && (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW"));
}
// Shell surfaces that can hold the foreground while the desktop is actually
// in front (no application is covering it). A null foreground is the same
// state on some Win+D transitions.
inline bool ShellFocus(HWND window) {
    if (!window) return true;
    wchar_t name[64]{};
    if (!GetClassNameW(window, name, 64)) return false;
    return !wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd") ||
           !wcscmp(name, L"ForegroundStaging");
}
inline bool WindowCloaked(HWND window) {
    DWORD cloaked = 0;
    return window && SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}
inline bool TransparentOverlay(HWND window) {
    if (!window) return true;
    const DWORD ex = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (ex & WS_EX_TRANSPARENT) return true;
    if (ex & WS_EX_LAYERED) {
        BYTE alpha = 255; DWORD flags = 0;
        if (GetLayeredWindowAttributes(window, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0) return true;
    }
    return false;
}
inline bool AuxiliaryWindow(HWND window) {
    wchar_t name[64]{};
    if (!window || !GetClassNameW(window, name, 64)) return false;
    if (!wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd") ||
        !wcscmp(name, L"MultitaskingViewFrame") || !wcscmp(name, L"TaskSwitcherWnd") ||
        !wcscmp(name, L"TXMiniSkin") || !wcscmp(name, L"ForegroundStaging") ||
        !wcscmp(name, L"CtrlNotifySink")) return true;
    const DWORD ex = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (!wcsncmp(name, L"HwndWrapper[", 12) && (ex & WS_EX_LAYERED) && (ex & WS_EX_TOOLWINDOW)) return true;
    if ((ex & WS_EX_NOACTIVATE) && (ex & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT))) return true;
    if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) return true;
    return false;
}
inline bool DesktopHostWindow(HWND window) {
    return window && ShellDesktop(window) &&
        (window == GetShellWindow() || FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr);
}
// Win+D can raise Explorer's desktop host above a fullscreen game without
// minimizing it or changing the reported foreground/QUNS state. Check the
// z-order directly, like DeskGlaze's desktop-layer exposure scan.
inline bool DesktopHostAbove(HWND window) {
    if (!window) return false;
    for (HWND above = GetWindow(window, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above) || IsIconic(above) || WindowCloaked(above)) continue;
        DWORD pid = 0; GetWindowThreadProcessId(above, &pid);
        if (pid == GetCurrentProcessId()) continue;
        if (DesktopHostWindow(above)) return true;
    }
    return false;
}
using shell_surface::ShellSurfaceImage;
using shell_surface::ExplorerSurfaceClass;
using shell_surface::ShellSurface;
inline bool ExclusiveNotificationState(QUERY_USER_NOTIFICATION_STATE state) {
    return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE;
}
inline bool ForegroundCoversMonitor(const RECT& bounds, const RECT& monitor, bool maximized, DWORD style,
                                   QUERY_USER_NOTIFICATION_STATE notification) {
    // Changing taskbar/work-area visibility can give an ordinary maximized
    // window the full monitor rectangle for a few frames. Chromium custom
    // frames may retain THICKFRAME without CAPTION, so account for both.
    // A borderless/POPUP fullscreen can also report IsZoomed: its geometry,
    // and genuine exclusive/presentation state, must continue to protect.
    const bool ordinaryFrame = !(style & WS_POPUP) &&
        ((style & WS_THICKFRAME) || (style & WS_CAPTION) == WS_CAPTION);
    return Covers(bounds, monitor) &&
        (!maximized || !ordinaryFrame || ExclusiveNotificationState(notification));
}
inline bool ForegroundCanOccludeContent(DWORD exStyle) {
    return !(exStyle & (WS_EX_LAYERED | WS_EX_TRANSPARENT));
}
// Keep geometry and notification-state decisions together. Clearing only the
// monitor list for a taskbar thumbnail would let stale QUNS fullscreen state
// immediately turn that same shell foreground into global suppression.
inline void ApplyForegroundProtection(Context& result, bool shellForeground, QUERY_USER_NOTIFICATION_STATE state) {
    result.exclusive = false;
    result.allDisplays = false;
    if (shellForeground) {
        result.fullscreen.clear();
        result.foreignForeground = false;
        result.foregroundBounds = {};
        return;
    }
    // QUNS is system-wide and can remain QUNS_RUNNING_D3D_FULL_SCREEN after
    // Win+D minimized the game. Only use it to relax the maximized-window
    // check for a genuinely covering foreground; never as geometry-free
    // global suppression.
    if (ExclusiveNotificationState(state) && result.foreignForeground && !result.fullscreen.empty())
        result.exclusive = true;
}
inline bool CoversAnyMonitor(const RECT& bounds) {
    struct Scan { const RECT* bounds; bool covered; } scan{&bounds, false};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        auto& value = *reinterpret_cast<Scan*>(data); MONITORINFO info{sizeof(info)};
        if (GetMonitorInfoW(monitor, &info) && Covers(*value.bounds, info.rcMonitor)) value.covered = true;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
    return scan.covered;
}
inline void RecordCoverage(Context& result, HWND window, const RECT& bounds,
                           QUERY_USER_NOTIFICATION_STATE state) {
    const auto exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (ForegroundCanOccludeContent(exStyle)) result.foregroundBounds = bounds;
    struct Scan {
        RECT bounds; bool maximized; DWORD style; QUERY_USER_NOTIFICATION_STATE notification;
        std::vector<RECT>* displays;
    } scan{bounds, IsZoomed(window) != FALSE,
           static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), state, &result.fullscreen};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        auto& value = *reinterpret_cast<Scan*>(data); MONITORINFO info{sizeof(info)};
        if (GetMonitorInfoW(monitor, &info) && ForegroundCoversMonitor(value.bounds, info.rcMonitor,
            value.maximized, value.style, value.notification)) value.displays->push_back(info.rcMonitor);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
}
inline Context Capture() {
    Context result; result.foreground = GetForegroundWindow();
    const HWND foreground = result.foreground;
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) state = QUNS_ACCEPTS_NOTIFICATIONS;
    DWORD pid = 0; if (foreground) GetWindowThreadProcessId(foreground, &pid);
    // A context menu is a transient modal window, never a foreground
    // application covering a monitor.
    const bool transientMenu = foreground && IsWindowVisible(foreground) &&
        (lume::window_ids::IsClass(foreground, L"#32768") ||
         lume::window_ids::IsClass(foreground, lume::window_ids::WidgetMenuClass) ||
         lume::window_ids::IsClass(foreground, lume::window_ids::GlassMenuClass));
    const bool desktopRaised = foreground && !transientMenu && DesktopHostAbove(foreground);
    const bool validForeground = !transientMenu && foreground && IsWindowVisible(foreground) && !IsIconic(foreground) &&
        !WindowCloaked(foreground) && !TransparentOverlay(foreground) && !AuxiliaryWindow(foreground) &&
        !ShellDesktop(foreground) && !ShellFocus(foreground) && !DesktopHostWindow(foreground) &&
        !desktopRaised && pid && pid != GetCurrentProcessId();
    bool shellForeground = false;
    if (validForeground) {
        result.foreignForeground = true;
        RECT bounds{};
        if (SUCCEEDED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) ||
            GetWindowRect(foreground, &bounds)) {
            RecordCoverage(result, foreground, bounds, state);
        }
    } else {
        // Foreground can be empty, iconic, shelly or stale during Win+D.
        // Like DeskGlaze's exposed-surface walk, scan the real Z-order for a
        // visible covering application above the desktop host. Offscreen
        // helper windows, cloaked input hosts and 1px DWM windows are ignored.
        HWND cover = nullptr; RECT coverBounds{};
        bool desktopFront = false;
        for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT)) {
            if (!IsWindowVisible(window) || IsIconic(window) || WindowCloaked(window) ||
                TransparentOverlay(window) || AuxiliaryWindow(window)) continue;
            if (DesktopHostWindow(window)) { desktopFront = true; break; }
            if (ShellDesktop(window)) continue;
            DWORD windowPid = 0; GetWindowThreadProcessId(window, &windowPid);
            if (!windowPid || windowPid == GetCurrentProcessId()) continue;
            RECT bounds{};
            if (!GetWindowRect(window, &bounds) || IsRectEmpty(&bounds) || !CoversAnyMonitor(bounds)) continue;
            cover = window; coverBounds = bounds; break;
        }
        if (cover) {
            result.foreground = cover;
            result.foreignForeground = true;
            RecordCoverage(result, cover, coverBounds, state);
        } else {
            if (desktopFront) shellForeground = true;
            else shellForeground = !foreground || ShellFocus(foreground) || desktopRaised ||
                ShellDesktop(foreground) || ShellDesktop(GetAncestor(foreground, GA_ROOT)) ||
                !IsWindowVisible(foreground) || IsIconic(foreground) ||
                WindowCloaked(foreground) || AuxiliaryWindow(foreground);
        }
    }
    ApplyForegroundProtection(result, shellForeground, state);
    result.displaysOff = displaysSuspended;
    struct DisplayScan { Context* result; } scan{&result};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        auto& value = *reinterpret_cast<DisplayScan*>(data);
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        Display display;
        display.bounds = info.rcMonitor;
        for (const auto& covered : value.result->fullscreen)
            if (Covers(covered, info.rcMonitor)) { display.fullscreen = true; break; }
        value.result->displays.push_back(display);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
    return result;
}
// Global budget for desktop surfaces, set on the watcher's UI thread.
inline thread_local bool balancedIdle=false;
inline thread_local bool balancedPolicyIdle=false;
inline thread_local std::function<bool(const Context&)> balancedPolicy;
inline thread_local bool fullscreenProtection=true;
// Interactive session display power: off suspends all desktop rendering and
// capture until the session display turns back on.
inline bool SetDisplaysSuspended(bool off) {
    const bool changed = displaysSuspended != off;
    displaysSuspended = off;
    return changed;
}
inline bool DisplaysSuspended() { return displaysSuspended; }
// Do not reload the system cursor scheme when a game takes foreground:
// SPI_SETCURSORS replaces the system cursor handles, and a fullscreen game
// has usually cached the previous handle for its hardware cursor. That
// invalidates the handle and leaves the in-game pointer invisible. Cursor
// overrides are cleaned up once at startup while no fullscreen app is active.
inline bool ProtectedOnDisplays(const RECT& bounds, const Context& state, bool hideFullscreen = true) {
    if (state.allDisplays || state.displaysOff) return true;
    if (!(hideFullscreen || state.exclusive)) return false;
    if (!state.displays.empty()) {
        for (const auto& display : state.displays)
            if (display.fullscreen && Intersects(bounds, display.bounds)) return true;
        return false;
    }
    // Synthetic contexts in tests only carry the covered monitor rectangles.
    return std::any_of(state.fullscreen.begin(), state.fullscreen.end(),
        [&](const RECT& display) { return Intersects(bounds, display); });
}
inline bool Protected(const RECT& bounds, const Context& state, bool hideFullscreen = true) {
    return fullscreenProtection && ProtectedOnDisplays(bounds,state,hideFullscreen);
}
inline thread_local Context context;
inline thread_local bool enabled = false, applying = false;
inline thread_local std::function<void(HWND, Kind, bool)> observer;
inline thread_local std::function<HWND()> applicationCeiling;
inline thread_local std::function<bool()> desktopForeground;
// Injection seam for isolated tests; production always reads the actual desktop.
inline thread_local std::function<Context()> contextReader;
inline Context ReadContext() { return contextReader ? contextReader() : Capture(); }
struct Entry {
    Kind kind; HWND owner; bool wanted; bool suppressed; bool pending = false;
    bool aboveApplications = false, hideFullscreen = true;
    bool contentOccluded = false;
    bool fullscreenBypass = false;
};
inline thread_local std::unordered_map<HWND, Entry> windows;
inline const Entry* IslandPolicy(const Entry& entry) {
    const Entry* current=&entry;
    for(unsigned depth=0;depth<8;++depth) {
        if(current->kind==Kind::Island)return current;
        const auto parent=windows.find(current->owner);
        if(parent==windows.end())break;
        current=&parent->second;
    }
    return nullptr;
}
inline bool Overlay(const Entry& entry) {
    const Entry* current=&entry;
    for(unsigned depth=0;depth<8;++depth) {
        if(current->kind==Kind::Island)return current->aboveApplications;
        if(current->kind==Kind::Popup&&current->aboveApplications)return true;
        const auto parent=windows.find(current->owner);
        if(parent==windows.end())break;
        current=&parent->second;
    }
    return false;
}
inline bool Suppressed(HWND window) {
    return window && GetPropW(window, lume::window_ids::LayerSuppressedProp) != nullptr;
}
inline bool Registered(HWND window) {
    return window && GetPropW(window, lume::window_ids::LayerRoleProp) != nullptr;
}
inline bool ResidentDesktop(const Entry& entry) {
    return !entry.owner && (entry.kind == Kind::Desktop || (entry.kind == Kind::Island && !Overlay(entry)));
}
inline bool WantsDesktop(HWND window) {
    const auto found = windows.find(window);
    return found != windows.end() && ResidentDesktop(found->second) && found->second.wanted;
}
// Explicit lifecycle hiding (for example a suspended clock) differs from
// Explorer minimizing/hiding a still-enabled resident surface during Win+D.
inline void WantHidden(HWND window) {
    const auto found = windows.find(window);
    if (found != windows.end()) found->second.wanted = false;
}
inline void RestoreDesktop(HWND window) {
    const auto found = windows.find(window);
    if (found == windows.end() || !ResidentDesktop(found->second) || !found->second.wanted ||
        found->second.suppressed || Suppressed(window) || !desktopForeground || !desktopForeground() ||
        (!IsIconic(window) && IsWindowVisible(window))) return;
    // Restore without activation. The module's restack handler immediately
    // places it inside its desktop band, under the same application ceiling.
    // No topmost transition is needed to undo Show Desktop minimization.
    ShowWindow(window, SW_SHOWNOACTIVATE);
}
inline bool DesktopFamily(HWND window) {
    const auto role=reinterpret_cast<ULONG_PTR>(GetPropW(window,lume::window_ids::LayerRoleProp));
    return role==static_cast<ULONG_PTR>(Kind::Desktop)+1 || role==static_cast<ULONG_PTR>(Kind::Popup)+1 ||
        role==static_cast<ULONG_PTR>(Kind::Island)+1;
}
inline bool Blocked(HWND window, const Entry& entry, const Context& state, const RECT* proposed = nullptr) {
    if (!enabled || entry.kind == Kind::ExplicitTool) return false;
    if (state.displaysOff) return true;
    if (entry.fullscreenBypass) return false;
    if (entry.owner && (!IsWindow(entry.owner) || Suppressed(entry.owner))) return true;
    if (entry.owner && entry.kind == Kind::Popup && !IsWindowVisible(entry.owner)) return true;
    RECT bounds{}; if(proposed)bounds=*proposed;else GetWindowRect(window, &bounds);
    if (IsRectEmpty(&bounds) && entry.owner) GetWindowRect(entry.owner, &bounds);
    const auto* island=IslandPolicy(entry);
    if (balancedIdle && entry.kind!=Kind::Editor) return true;
    // The island exposes its own fullscreen switch. Desktop capture policy
    // must not turn that explicit choice off along with ordinary widgets.
    return island ? ProtectedOnDisplays(bounds,state,island->hideFullscreen) : Protected(bounds,state);
}
inline void HideCompanions(HWND owner) {
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        const HWND parent = reinterpret_cast<HWND>(data);
        if (GetPropW(window, lume::window_ids::GlassSurfaceOwnerProp) == parent) {
            // The material worker owns this HWND and checks the owner's current
            // suppression flag before every show; never wait on that thread here.
            PostMessageW(window, lume::window_ids::GlassRestackMessage, 0, 0);
            ShowWindowAsync(window, SW_HIDE);
        } else if (GetPropW(window, lume::window_ids::DesktopCompanionOwnerProp) == parent) {
            ShowWindowAsync(window, SW_HIDE);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(owner));
}
inline UINT RestackMessage() { static const UINT value = RegisterWindowMessageW(L"Lume.DesktopLevel.v1"); return value; }
inline UINT PolicyMessage() { static const UINT value = RegisterWindowMessageW(L"Lume.DisplayPolicy.v1"); return value; }
inline UINT ContentVisibilityMessage() { static const UINT value = RegisterWindowMessageW(L"Lume.ContentVisibility.v1"); return value; }
inline bool ContentOccluded(HWND window) {
    if (!enabled || !context.foreignForeground || IsRectEmpty(&context.foregroundBounds)) return false;
    const auto found = windows.find(window);
    if (found == windows.end()) return false;
    const Entry* entry=&found->second;
    for(unsigned depth=0;entry->owner&&depth<8;++depth) {
        const auto owner=windows.find(entry->owner);if(owner==windows.end())return false;entry=&owner->second;
    }
    if(!ResidentDesktop(*entry)||entry->fullscreenBypass)return false;
    RECT bounds{};
    return GetWindowRect(window, &bounds) && !IsRectEmpty(&bounds) && Covers(context.foregroundBounds, bounds);
}
inline bool ContentVisible(HWND window) {
    return window && IsWindowVisible(window) && !IsIconic(window) && !Suppressed(window) && !ContentOccluded(window);
}
inline void Apply(HWND window) {
    const auto found = windows.find(window); if (found == windows.end() || !IsWindow(window)) return;
    const bool occluded = ContentOccluded(window);
    if (found->second.contentOccluded != occluded) {
        found->second.contentOccluded = occluded;
        if(occluded)SetPropW(window,lume::window_ids::ContentOccludedProp,reinterpret_cast<HANDLE>(1));
        else RemovePropW(window,lume::window_ids::ContentOccludedProp);
        PostMessageW(window, ContentVisibilityMessage(), 0, 0);
        // Only on coverage transitions. Wake worker-owned material HWNDs
        // without restacking, hiding or waiting for their message threads.
        EnumWindows([](HWND surface,LPARAM owner)->BOOL {
            if(GetPropW(surface,lume::window_ids::GlassSurfaceOwnerProp)==reinterpret_cast<HWND>(owner))
                PostMessageW(surface,ContentVisibilityMessage(),0,0);
            return TRUE;
        },reinterpret_cast<LPARAM>(window));
    }
    const Entry previous = found->second;
    const bool blocked = Blocked(window, previous, context);
    if (blocked == previous.suppressed && !(Suppressed(window) && !blocked) &&
        !(blocked && IsWindowVisible(window))) return;
    found->second.suppressed = blocked;
    const bool wasApplying = applying; applying = true;
    if (blocked) {
        SetPropW(window, lume::window_ids::LayerSuppressedProp, reinterpret_cast<HANDLE>(1));
        if (previous.kind == Kind::Popup) {
            found->second.wanted = false;
        }
        if (previous.kind == Kind::Popup || previous.kind == Kind::Desktop || previous.kind == Kind::Island)
            SendMessageW(window, WM_CANCELMODE, 0, 0);
        if (GetCapture() == window) ReleaseCapture();
        if (IsWindow(window)) ShowWindow(window, SW_HIDE);
        HideCompanions(window);
    } else {
        RemovePropW(window, lume::window_ids::LayerSuppressedProp);
        if (previous.wanted) {
            // Reappear at the bottom first. The module's normal placement code
            // repairs its band, without a one-frame jump over an application.
            const HWND ceiling = applicationCeiling ? applicationCeiling() : nullptr;
            SetWindowPos(window, Overlay(previous)?HWND_TOPMOST:
                previous.kind == Kind::Editor && ceiling ? ceiling : HWND_BOTTOM, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
            PostMessageW(window, RestackMessage(), 0, 0);
        }
    }
    applying = wasApplying;
    if (observer) observer(window, previous.kind, blocked);
}
inline void Update(const Context& next) {
    context = next;
    std::vector<HWND> roots, children;
    for (const auto& pair : windows) (pair.second.owner ? children : roots).push_back(pair.first);
    for (const auto window : roots) Apply(window);
    for (const auto window : children) Apply(window);
}
inline void Refresh() {
    if (!enabled) return;
    auto next=ReadContext();
    balancedPolicyIdle=balancedPolicy && balancedPolicy(next);
    balancedIdle=fullscreenProtection && balancedPolicyIdle;
    Update(next);
}
inline void WantVisible(HWND window) {
    const auto i=windows.find(window);if(i==windows.end())return;
    i->second.wanted=true;
    if(enabled)context=ReadContext();
    Apply(window);
}
inline void Start(bool protectFullscreen = true) {
    fullscreenProtection = protectFullscreen;
    displaysSuspended = false;
    enabled = true;
    Refresh();
}
inline void Stop() {
    enabled = false;
    fullscreenProtection = true;
    displaysSuspended = false;
    balancedPolicy={}; balancedIdle=false; balancedPolicyIdle=false;
    Update({}); observer = {}; desktopForeground = {};
}
inline LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (message == RestackMessage()) RestoreDesktop(window);
    if(message==PolicyMessage()) {
        const auto i=windows.find(window);if(i!=windows.end())i->second.pending=false;
        if(enabled)context=ReadContext();Apply(window);return 0;
    }
    if (message == WM_NCDESTROY) {
        windows.erase(window); RemovePropW(window, lume::window_ids::LayerSuppressedProp);
        RemovePropW(window,lume::window_ids::ContentOccludedProp);
        desktop_peek::Forget(window);
        RemovePropW(window, lume::window_ids::LayerRoleProp); RemoveWindowSubclass(window, Procedure, id);
        return DefSubclassProc(window, message, w, l);
    }
    if (message == WM_WINDOWPOSCHANGING && l) {
        auto* position = reinterpret_cast<WINDOWPOS*>(l);
        auto found = windows.find(window);
        if (found != windows.end() && !applying) {
            if (position->flags & SWP_HIDEWINDOW) {
                const bool desktopTransition = ResidentDesktop(found->second) &&
                    (IsIconic(window) || (desktopForeground && desktopForeground()));
                if (!desktopTransition) found->second.wanted = false;
            }
            if (position->flags & SWP_SHOWWINDOW) {
                found->second.wanted = true;
                if (enabled) context = ReadContext();
            }
            RECT proposed{};GetWindowRect(window,&proposed);
            const LONG width=proposed.right-proposed.left,height=proposed.bottom-proposed.top;
            if(!(position->flags&SWP_NOMOVE)){proposed.left=position->x;proposed.top=position->y;proposed.right=proposed.left+width;proposed.bottom=proposed.top+height;}
            if(!(position->flags&SWP_NOSIZE)){proposed.right=proposed.left+position->cx;proposed.bottom=proposed.top+position->cy;}
            if (Blocked(window, found->second, context,&proposed)) {
                if(found->second.kind==Kind::Popup)found->second.wanted=false;
                SetPropW(window, lume::window_ids::LayerSuppressedProp, reinterpret_cast<HANDLE>(1));
                position->flags = (position->flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW | SWP_NOACTIVATE;
                if(!found->second.pending)found->second.pending=PostMessageW(window,PolicyMessage(),0,0)!=FALSE;
            } else if((position->flags&SWP_SHOWWINDOW) && (found->second.suppressed || Suppressed(window))) {
                // A deliberate show can follow its owner's restoration before
                // the queued family refresh. Clear the old policy state now;
                // otherwise a later protection event may skip hiding this popup.
                found->second.suppressed=false;
                RemovePropW(window,lume::window_ids::LayerSuppressedProp);
            }
            if (found->second.kind != Kind::ExplicitTool && !found->second.fullscreenBypass &&
                !Overlay(found->second) && !(position->flags & SWP_NOZORDER) &&
                position->hwndInsertAfter == HWND_TOPMOST) {
                const HWND ceiling = applicationCeiling ? applicationCeiling() : nullptr;
                position->hwndInsertAfter = found->second.kind == Kind::Popup && ceiling ? ceiling : HWND_NOTOPMOST;
                position->flags |= SWP_NOACTIVATE | SWP_NOOWNERZORDER;
            }
            if(enabled && found->second.kind==Kind::Popup && !found->second.fullscreenBypass && !Overlay(found->second) && context.foreignForeground &&
               ((position->flags&SWP_SHOWWINDOW)||!(position->flags&SWP_NOZORDER)) && applicationCeiling) {
                if(const HWND ceiling=applicationCeiling()){
                    position->hwndInsertAfter=ceiling;position->flags&=~SWP_NOZORDER;
                    position->flags|=SWP_NOACTIVATE|SWP_NOOWNERZORDER;
                }
            }
        }
    }
    return DefSubclassProc(window, message, w, l);
}
inline bool Register(HWND window, Kind kind, HWND owner = nullptr, bool aboveApplications = false, bool hideFullscreen = true) {
    if (!window || GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) return false;
    if (windows.count(window)) return true;
    if (!SetWindowSubclass(window, Procedure, 0x4c5952, 0)) return false;
    const auto inserted=windows.emplace(window, Entry{kind,owner,IsWindowVisible(window)!=FALSE,false,false,
        kind==Kind::Island&&aboveApplications,hideFullscreen});
    SetPropW(window, lume::window_ids::LayerRoleProp, reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(kind) + 1));
    // Aero Peek previews another application by fading ordinary windows. The
    // Dock, widgets and their display companions remain part of the desktop,
    // including an island the user keeps above apps. Editors and transient
    // popups retain normal preview behavior; the manager is never registered
    // as a desktop surface. Fullscreen suppression still hides these HWNDs.
    if (kind == Kind::Desktop || kind == Kind::Island) desktop_peek::SetExcluded(window, true);
    if (kind != Kind::ExplicitTool && !Overlay(inserted.first->second) && (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))
        SetWindowPos(window,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
    if (enabled) { context = ReadContext(); Apply(window); }
    return true;
}
inline void ConfigureIsland(HWND window,bool aboveApplications,bool hideFullscreen) {
    const auto found=windows.find(window);
    if(found==windows.end()||found->second.kind!=Kind::Island)return;
    found->second.aboveApplications=aboveApplications;found->second.hideFullscreen=hideFullscreen;
    if(enabled){context=ReadContext();Apply(window);}
}
inline void ConfigurePopupOverlay(HWND window,bool aboveApplications) {
    const auto root=windows.find(window);
    if(root==windows.end()||root->second.kind!=Kind::Popup||
       root->second.aboveApplications==aboveApplications)return;
    struct Member { HWND window; unsigned depth; bool overlay; };
    std::vector<Member> family;
    for(const auto& pair:windows) {
        HWND current=pair.first;
        for(unsigned depth=0;depth<8;++depth) {
            if(current==window){family.push_back({pair.first,depth,Overlay(pair.second)});break;}
            const auto ancestor=windows.find(current);
            if(ancestor==windows.end()||!ancestor->second.owner)break;
            current=ancestor->second.owner;
        }
    }
    root->second.aboveApplications=aboveApplications;
    if(enabled)context=ReadContext();
    std::stable_sort(family.begin(),family.end(),[](const Member& a,const Member& b){return a.depth<b.depth;});
    for(const auto& member:family) {
        Apply(member.window);
        const auto found=windows.find(member.window);
        if(found==windows.end()||!IsWindow(member.window))continue;
        const bool overlay=Overlay(found->second);
        if(overlay==member.overlay)continue;
        // Preserve visibility, focus and fullscreen suppression while changing
        // the temporary Z band. A hidden popup must also lose stale topmost.
        if(!overlay||(IsWindowVisible(member.window)&&!Suppressed(member.window))) {
            SetWindowPos(member.window,overlay?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,
                SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
        }
    }
}
inline bool SetFullscreenBypass(HWND window,bool bypass) {
    const auto found=windows.find(window);
    if(found==windows.end())return false;
    if(found->second.kind==Kind::Popup) {
        const auto owner=windows.find(found->second.owner);
        if(bypass&&(owner==windows.end()||!owner->second.fullscreenBypass))return false;
    } else if(found->second.kind!=Kind::Desktop)return false;
    if(found->second.fullscreenBypass==bypass)return true;
    found->second.fullscreenBypass=bypass;
    if(enabled){context=ReadContext();Apply(window);}
    if(bypass)EnumWindows([](HWND surface,LPARAM owner)->BOOL {
        if(GetPropW(surface,lume::window_ids::GlassSurfaceOwnerProp)==reinterpret_cast<HWND>(owner))
            PostMessageW(surface,lume::window_ids::GlassRestackMessage,0,0);
        return TRUE;
    },reinterpret_cast<LPARAM>(window));
    return true;
}
} // namespace lume::platform::windows::window_layer
