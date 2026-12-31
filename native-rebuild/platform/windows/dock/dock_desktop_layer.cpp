#include "platform/windows/dock/dock_desktop_layer.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include <dwmapi.h>
#include <algorithm>
#include <cwchar>
#include <vector>

namespace lume::platform::windows {
namespace {
thread_local std::vector<DockDesktopLayer*> watchers;
bool OwnOverlay(HWND window) {
    // Do not exempt the whole process: Lume's management/music window must
    // cover the Dock just like a browser or game. Only desktop surfaces and
    // the launchpad's own window family are part of the Dock interaction.
    for (unsigned depth = 0; window && depth < 16; ++depth) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId()) return false;
        if (desktop_level::IsDesktopWidget(window)) return true;
        wchar_t name[64]{};
        if (GetClassNameW(window, name, 64) && (wcscmp(name, lume::window_ids::LaunchpadClass) == 0 ||
            wcscmp(name, lume::window_ids::CollectionPopupClass) == 0)) return true;
        if (const HWND owner = desktop_level::SurfaceOwner(window)) window = owner;
        else window = GetWindow(window, GW_OWNER);
    }
    return false;
}
bool ShellDesktop(HWND window, HWND host, DWORD shellPid) {
    if (window == host) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!shellPid || pid != shellPid) return false;
    wchar_t name[32]{};
    return GetClassNameW(window, name, 32) &&
           (wcscmp(name, L"WorkerW") == 0 || wcscmp(name, L"Progman") == 0);
}
HWND ApplicationCeiling(HWND host) {
    struct Search { HWND host, last; DWORD shellPid; bool desktop; } search{
        host, nullptr, 0, desktop_level::DesktopForeground(host)};
    GetWindowThreadProcessId(GetShellWindow(), &search.shellPid);
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        if (result.desktop && window == result.host) return FALSE;
        if (!IsWindowVisible(window) || IsIconic(window) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)) ||
            OwnOverlay(window) || ShellDesktop(window, result.host, result.shellPid) ||
            desktop_level::NotificationSink(window)) return TRUE;
        RECT bounds{};
        if (!GetWindowRect(window, &bounds) || IsRectEmpty(&bounds)) return TRUE;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
        // EnumWindows visits top to bottom. The lowest normal application
        // (including its glass/owned popups) is the strict upper boundary.
        result.last = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.last;
}
// Ordinary applications cover a resident Dock through z-order, never SW_HIDE.
// Only the shared foreground fullscreen/exclusive policy suppresses its monitor.
bool FullscreenProtected(HWND bar) {
    RECT area{};GetWindowRect(bar,&area);
    return window_layer::enabled && (window_layer::balancedIdle || window_layer::Protected(area,window_layer::ReadContext()));
}
constexpr UINT Flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
HWND NextVisible(HWND window) {
    for (window=GetWindow(window,GW_HWNDNEXT);window&&!IsWindowVisible(window);window=GetWindow(window,GW_HWNDNEXT)) {}
    return window;
}
// GetWindow returns null both at the top of the Z order and on failure. A
// failure must never be mistaken for "nothing above": Win+D fallback code
// would then pick HWND_TOP and raise the Dock over applications.
bool PreviousChecked(HWND window, HWND& previous) {
    SetLastError(ERROR_SUCCESS);
    previous = GetWindow(window, GW_HWNDPREV);
    return previous != nullptr || GetLastError() == ERROR_SUCCESS;
}
// A native Shell context menu (class #32768) is modal and must stay above the
// Dock. Its foreground/reorder events used to restack the Dock pair over it:
// the lower rows were clipped by the bar and the menu text was refracted by
// the liquid-glass material. Only menus overlapping the bar matter here.
HWND OverlappingMenu(RECT area) {
    struct Search { RECT area; HWND menu; } search{area, nullptr};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        wchar_t name[32]{};
        if (!IsWindowVisible(window) || !GetClassNameW(window, name, 32) ||
            wcscmp(name, L"#32768")) return TRUE;
        RECT bounds{}, overlap{};
        if (!GetWindowRect(window, &bounds) || !IntersectRect(&overlap, &bounds, &result.area)) return TRUE;
        result.menu = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.menu;
}
// System surfaces that temporarily own the foreground above ordinary windows.
// Restacking over one of them makes the Dock steal the top of the screen from
// an IME candidate list, the Alt+Tab switcher or Start/Search. Their destroy or
// reorder event asks us to place again once they are gone.
bool TemporaryOverlayClass(const wchar_t* name) {
    return wcscmp(name, L"IME") == 0 || wcscmp(name, L"MSCTFIME UI") == 0 ||
           wcscmp(name, L"Xaml_WindowedPopupClass") == 0 || wcscmp(name, L"MultitaskingViewFrame") == 0 ||
           wcscmp(name, L"TaskSwitcherWnd") == 0;
}
bool OverlappingTemporaryOverlay(RECT area) {
    struct Search { RECT area; bool found; } search{area, false};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        wchar_t name[64]{};
        if (!IsWindowVisible(window) || !GetClassNameW(window, name, 64) || !TemporaryOverlayClass(name)) return TRUE;
        RECT bounds{}, overlap{};
        if (!GetWindowRect(window, &bounds) || !IntersectRect(&overlap, &bounds, &result.area)) return TRUE;
        result.found = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}
bool OverlayAbove(HWND icons) {
    for (HWND window=GetWindow(icons,GW_HWNDPREV);window;window=GetWindow(window,GW_HWNDPREV))
        if (IsWindowVisible(window) && !(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
            OwnOverlay(window)) return true;
    return false;
}
void Demote(HWND window) {
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        desktop_level::PlacementScope placement(window);
        // Leave the overlay band without first disappearing behind Explorer.
        SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, Flags);
    }
}
// A fullscreen game can cache or hide its hardware cursor while it owns the
// foreground. Before the Dock is shown over it, take foreground ownership the
// same way DeskGlaze does for panels opened over a fullscreen game: the game
// loses focus, Windows returns to normal cursor handling, and our own windows
// answer WM_SETCURSOR explicitly. The previous foreground is restored only if
// the Dock still owns focus when the summon ends.
bool ForeignForeground(HWND window) {
    DWORD pid = 0;
    return window && window != GetDesktopWindow() && IsWindowVisible(window) && !IsIconic(window) &&
           GetWindowThreadProcessId(window, &pid) && pid && pid != GetCurrentProcessId();
}
void TakeOwnForeground(HWND window) {
    if (!window || !IsWindow(window)) return;
    if (GetForegroundWindow() == window) {
        SetFocus(window);
        return;
    }
    SetForegroundWindow(window);
    if (GetForegroundWindow() == window) {
        SetFocus(window);
        return;
    }
    const HWND front = GetForegroundWindow();
    const DWORD self = GetCurrentThreadId();
    const DWORD foreground = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    const bool attached = foreground && foreground != self && !IsHungAppWindow(front) &&
                          AttachThreadInput(self, foreground, TRUE);
    if (attached) {
        SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        SetForegroundWindow(window);
        AttachThreadInput(self, foreground, FALSE);
    }
    if (GetForegroundWindow() == window) SetFocus(window);
}
}  // namespace

void DockDesktopLayer::Start(HWND icons, HWND bar) {
    Stop();
    icons_ = icons;
    bar_ = bar;
    watchers.push_back(this);
    if (alwaysOnTop_) Request();
    constexpr DWORD ranges[][2]{{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_REORDER},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}};
    for (std::size_t i = 0; i < hooks_.size(); ++i)
        hooks_[i] = SetWinEventHook(ranges[i][0], ranges[i][1], nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT);
    // The normal path is event-driven, with no per-frame window enumeration.
    // Keep a bounded fallback only if Windows could not install every hook.
    fallback_ = std::find(hooks_.begin(), hooks_.end(), nullptr) != hooks_.end();
    if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
}
void DockDesktopLayer::SetAlwaysOnTop(bool enabled) {
    if (alwaysOnTop_ == enabled) return;
    alwaysOnTop_ = enabled;
    Request();
}
void DockDesktopLayer::SetSummonEndedCallback(std::function<void()> callback) {
    summonEnded_ = std::move(callback);
}
void DockDesktopLayer::Stop() {
    EndSummon(false);
    for (auto& hook : hooks_) { if (hook) UnhookWinEvent(hook); hook = nullptr; }
    if (icons_) KillTimer(icons_, FallbackTimer);
    watchers.erase(std::remove(watchers.begin(), watchers.end(), this), watchers.end());
    icons_ = bar_ = nullptr;
    lowerDeadline_ = 0;
    pending_ = fallback_ = false;
    summon_ = {};
    state_ = Presentation::Resident;
}
void DockDesktopLayer::Consumed() {
    pending_ = false;
    // A hidden Dock will not call Place() after consuming the timer.
    if (lowerDeadline_ && !IsWindowVisible(icons_)) EndLowering();
    else if (lowerDeadline_ && GetTickCount64() >= lowerDeadline_) KillTimer(icons_, FallbackTimer);
}
void DockDesktopLayer::EndLowering() {
    if (!lowerDeadline_) return;
    lowerDeadline_ = 0;
    if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
    else KillTimer(icons_, FallbackTimer);
}
bool DockDesktopLayer::WaitingForGlass(HWND anchor) {
    // The glass worker may be busy in WGC. Never wait for its message
    // synchronously or retain a foreign HWND across dispatches. Each retry
    // goes through Place(), rechecking fullscreen, desktop and the ceiling.
    const auto now = GetTickCount64();
    if (lowerDeadline_ && now >= lowerDeadline_) return false;
    for (HWND window = GetWindow(anchor, GW_HWNDPREV); window; window = GetWindow(window, GW_HWNDPREV)) {
        if (window == icons_) break;
        if (GetPropW(window, window_ids::GlassSurfaceOwnerProp) != bar_ || !IsWindowVisible(window)) continue;
        if (lowerDeadline_) return true;
        // A stalled compositor must not keep the Dock over an application.
        if (!SetTimer(icons_, FallbackTimer, 16, nullptr)) return false;
        lowerDeadline_ = now + 48;
        return true;
    }
    return false;
}
void DockDesktopLayer::Request() {
    if (!pending_ && icons_ && (Covered() || IsWindowVisible(icons_) || IsWindowVisible(bar_) || window_layer::WantsDesktop(icons_)))
        pending_ = PostMessageW(icons_, Message, 0, 0) != FALSE;
}
void CALLBACK DockDesktopLayer::Event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object,
                                      LONG child, DWORD, DWORD) {
    if (event >= EVENT_OBJECT_CREATE) {
        if (object != OBJID_WINDOW || child != CHILDID_SELF) return;
        if (IsWindow(window) && window != GetDesktopWindow() && GetAncestor(window, GA_ROOT) != window) return;
        if (OwnOverlay(window)) return;  // our own placements cannot feed back
    } else if (event == EVENT_SYSTEM_FOREGROUND && window && OwnOverlay(window)) {
        // The launchpad (or a widget) taking the foreground does not move any
        // application. A restack here enumerated every window mid-opening and
        // cost the launchpad's first frames; the next real change still lands.
        return;
    }
    for (auto* watcher : watchers)
        if (std::find(watcher->hooks_.begin(), watcher->hooks_.end(), hook) != watcher->hooks_.end())
            watcher->Request();
}
bool DockDesktopLayer::PlaceSummoned() {
    EndLowering();
    KillTimer(icons_, FallbackTimer);
    // Steady state must not touch the pair: repeatedly promoting bar then
    // icons makes them swap for a frame on every desktop tick.
    const auto topmost = [](HWND window) {
        return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    if (IsWindowVisible(icons_) && IsWindowVisible(bar_) && !IsIconic(icons_) && !IsIconic(bar_) &&
        topmost(icons_) && topmost(bar_) && desktop_level::Above(icons_, bar_)) {
        desktop_level::KeepOwnedGlassBelow(bar_);
        return true;
    }
    bool ok = true;
    for (const HWND window : {bar_, icons_}) {
        desktop_level::PlacementScope placement(window);
        ok = SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW) != FALSE && ok;
    }
    desktop_level::KeepOwnedGlassBelow(bar_);
    return ok;
}
void DockDesktopLayer::EndSummon(bool notify) {
    const bool wasRequested = summon_.requested;
    const bool hadBypass = summon_.fullscreen;
    const HWND returnForeground = summon_.returnForeground;
    if (returnForeground && IsWindow(returnForeground)) {
        const HWND foreground = GetForegroundWindow();
        // The user may have clicked another application while the Dock was
        // summoned. Return focus only when the Dock still owns it.
        if (foreground == icons_ || foreground == bar_) {
            if (IsIconic(returnForeground)) ShowWindowAsync(returnForeground, SW_RESTORE);
            else if (!IsWindowVisible(returnForeground)) ShowWindowAsync(returnForeground, SW_SHOWNOACTIVATE);
            SetForegroundWindow(returnForeground);
        }
    }
    summon_ = {};
    if (hadBypass) {
        if (bar_) window_layer::SetFullscreenBypass(bar_, false);
        if (icons_) window_layer::SetFullscreenBypass(icons_, false);
    }
    if (state_ == Presentation::Summoned)
        state_ = alwaysOnTop_ ? Presentation::Topmost : Presentation::Resident;
    if (wasRequested && notify && summonEnded_) summonEnded_();
}
DockDesktopLayer::Presentation DockDesktopLayer::DesiredPresentation(bool fullscreenBlocking) const {
    if (summon_.requested) return Presentation::Summoned;
    if (window_layer::balancedIdle) return Presentation::Hidden;
    if (fullscreenBlocking) return Presentation::Hidden;
    return alwaysOnTop_ ? Presentation::Topmost : Presentation::Resident;
}
void DockDesktopLayer::Place() {
    if (!icons_ || !bar_) return;
    // Derived summon lifetime: a summon started over a fullscreen target ends
    // as soon as Win+D (or anything else) exposes the desktop. The observer is
    // notified from this single transition, so no caller keeps a second bool.
    // Taking foreground for the summon can make a game minimize or hide itself
    // on focus loss; that is not a desktop exposure, so keep the summon until
    // the target actually disappears or the user dismisses it.
    const bool summonTargetHidden = summon_.returnForeground &&
        IsWindow(summon_.returnForeground) &&
        (!IsWindowVisible(summon_.returnForeground) || IsIconic(summon_.returnForeground));
    if (summon_.requested && !summon_.startedOnDesktop && !summonTargetHidden &&
        desktop_level::SyncDesktopState(false))
        EndSummon(true);
    const bool fullscreenBlocking = FullscreenProtected(bar_);
    if (summon_.requested && !summon_.fullscreen && fullscreenBlocking)
        EndSummon(false);
    const Presentation desired = DesiredPresentation(fullscreenBlocking);
    const bool summoning = desired == Presentation::Summoned;
    RECT barArea{};
    // Only an actually visible, unsuppressed Dock owns the menu band. A stray
    // menu event while the Dock is hidden for fullscreen protection or Win+D
    // must never resurrect it over a game or over the shown desktop.
    if (!summoning && desired != Presentation::Hidden && IsWindowVisible(bar_) && IsWindowVisible(icons_) &&
        !window_layer::Suppressed(bar_) && !window_layer::Suppressed(icons_) &&
        GetWindowRect(bar_, &barArea)) {
        if (const HWND menu = OverlappingMenu(barArea)) {
            // Windows owns the menu window; do not compete with it for the
            // top of the band. Drop the whole Dock pair (and its worker-owned
            // glass) below the menu, then leave the placement alone until the
            // destroy/reorder event that arrives when the menu closes.
            Demote(bar_);
            Demote(icons_);
            state_ = desired;
            if (desktop_level::Above(icons_, menu) || desktop_level::Above(bar_, menu)) {
                desktop_level::PlacementScope placement(icons_);
                SetWindowPos(icons_, menu, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
            }
            {
                desktop_level::PlacementScope placement(bar_);
                if (GetWindow(icons_, GW_HWNDNEXT) != bar_)
                    SetWindowPos(bar_, icons_, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
            }
            desktop_level::KeepOwnedGlassBelow(bar_);
            return;
        }
        if (OverlappingTemporaryOverlay(barArea)) {
            state_ = desired;
            return;
        }
    }
    if (summoning) {
        EndLowering();
        state_ = desired;
        PlaceSummoned();
        return;
    }
    if (window_layer::balancedIdle) {
        EndLowering();
        // The shared foreground watcher resumes every display. An invisible
        // Dock needs neither its own recovery timer nor a desktop Z-order scan.
        KillTimer(icons_, FallbackTimer);
        state_ = desired;
        window_layer::Apply(icons_);
        window_layer::Apply(bar_);
        return;
    }
    const bool hidden = desired == Presentation::Hidden;
    if (hidden != (state_ == Presentation::Hidden)) {
        // Win+D can raise the desktop without a foreground change; sync the
        // shared policy flags before RestoreDesktop checks Suppressed().
        if (window_layer::enabled) window_layer::Refresh();
        EndLowering();
        state_ = desired;
        // Recheck while protected so a missed foreground event cannot leave it hidden.
        if (hidden) SetTimer(icons_, FallbackTimer, 700, nullptr);
        else if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
        else KillTimer(icons_, FallbackTimer);
    }
    const bool covered = state_ == Presentation::Hidden;
    desktop_level::SyncDesktopState(false);
    window_layer::RestoreDesktop(icons_);
    // The bar follows the icon root, including its minimized state. Its
    // application ceiling and visibility are restored as the same pair below.
    if (desktop_level::DesktopForeground() && !window_layer::Suppressed(icons_) && IsIconic(bar_))
        ShowWindow(bar_, SW_SHOWNOACTIVATE);
    const HWND host = desktop_level::Host();
    const HWND ceiling = covered ? nullptr : ApplicationCeiling(host);
    // Explorer destroys many child/IME HWNDs while navigating. A queued
    // destroy event no longer tells us whether its HWND was a top-level app.
    // Reconcile real changes, but never move an already-correct Dock pair:
    // moving its UI-owned bar makes the worker-owned glass follow later.
    if (!covered && desired == Presentation::Resident && host && IsWindowVisible(icons_) && IsWindowVisible(bar_) &&
        !IsIconic(icons_) && !IsIconic(bar_) &&
        !(GetWindowLongPtrW(icons_,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
        !(GetWindowLongPtrW(bar_,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
        NextVisible(icons_)==bar_ && desktop_level::Above(bar_,host) &&
        (!ceiling || desktop_level::Above(ceiling,icons_)) && !OverlayAbove(icons_)) {
        EndLowering();
        state_ = Presentation::Resident;
        const HWND below=NextVisible(bar_);
        if (!below || desktop_level::SurfaceOwner(below)!=bar_)
            desktop_level::KeepOwnedGlassBelow(bar_);
        return;
    }
    // Show or hide only when visibility changes; even an unchanged show can
    // cause Windows to reorder owned input-method windows.
    for (const HWND window : {icons_, bar_}) {
        if ((IsWindowVisible(window)!=FALSE)==!covered) continue;
        desktop_level::PlacementScope placement(window);
        SetWindowPos(window, nullptr, 0, 0, 0, 0, Flags | SWP_NOZORDER | (covered ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    }
    if (covered) {
        state_ = desired;
        return;
    }
    // Upstream #233: below normal applications the Dock can only sample the
    // wallpaper, so its liquid glass changes as soon as the Lume manager
    // window closes. Opting into always-on-top keeps the pair above normal
    // windows and gives the glass a stable foreground source.
    if (desired == Presentation::Topmost) {
        EndLowering();
        KillTimer(icons_, FallbackTimer);
        state_ = desired;
        for (const HWND window : {bar_, icons_}) {
            desktop_level::PlacementScope placement(window);
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
        }
        desktop_level::KeepOwnedGlassBelow(bar_);
        return;
    }
    state_ = desired;
    Demote(bar_);
    // A raised/rebuilding Explorer host may be above applications. In that
    // inconsistent state prefer being covered by the desktop over covering an
    // application. Missing hosts likewise fall back to the bottom, never TOP.
    HWND anchor = ceiling ? ceiling : (host ? HWND_TOP : HWND_BOTTOM);
    // While the desktop is shown (Win+D, taskbar corner) Explorer holds the
    // foreground and Windows ignores HWND_TOP from this background process:
    // insert right after the window above the desktop host instead.
    if (!ceiling && host && desktop_level::DesktopForeground(host)) {
        HWND above = nullptr;
        bool queryOk = PreviousChecked(host, above);
        for (unsigned guard = 0; queryOk && above &&
             (above == icons_ || above == bar_ || desktop_level::InDesktopLayer(above)); ++guard) {
            if (guard >= 4096 || !PreviousChecked(above, above)) { queryOk = false; break; }
        }
        // Inserting after a topmost taskbar/overlay promotes an unowned
        // window into its topmost band. The next idle sweep then demotes
        // icons and bar separately, briefly leaving the glass above icons,
        // before promoting them again. Stay in the normal band instead.
        if (!queryOk) {
            // A failed Z-order query is not the top of the desktop chain.
            // Join the shared anchor above the host (or the host itself);
            // never fall through to HWND_TOP.
            anchor = desktop_level::desktopPlacementAnchor.AboveHost(host);
            if (!anchor) anchor = host;
        } else if (above && !(GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) anchor = above;
        // Only topmost windows (the island, the taskbar) above the raised
        // desktop: HWND_TOP would be ignored and the Dock would stay under it.
        // Join the shared placement anchor at the top of the normal band.
        else if (const HWND sibling = desktop_level::desktopPlacementAnchor.AboveHost(host)) anchor = sibling;
    }
    // When lowering the group below an application, move the background and
    // its worker-owned glass first. Lowering icons first exposes the glass
    // above them until the later calls finish (and can capture the icons).
    // Raising the group retains the opposite order below: icons, bar, glass.
    if (anchor != HWND_TOP && anchor != HWND_BOTTOM && desktop_level::Above(icons_, anchor)) {
        desktop_level::PlacementScope placement(bar_);
        if (NextVisible(anchor) == bar_ || SetWindowPos(bar_, anchor, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW)) {
            desktop_level::KeepOwnedGlassBelow(bar_);
            if (WaitingForGlass(anchor)) return;
        }
    } else if (GetWindowLongPtrW(icons_, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        // On the bare desktop there is no application anchor. The bar has
        // left the topmost band but its glass may still be above the desktop.
        // Keep icons in front for that worker's bounded asynchronous restack.
        desktop_level::KeepOwnedGlassBelow(bar_);
        if (WaitingForGlass(bar_)) return;
    }
    Demote(icons_);
    EndLowering();
    {
        desktop_level::PlacementScope placement(icons_);
        UINT flags = Flags | SWP_SHOWWINDOW;
        if ((ceiling && desktop_level::Above(ceiling, icons_) &&
             (!host || desktop_level::Above(icons_, host))) ||
            (anchor == HWND_TOP && (!GetWindow(icons_, GW_HWNDPREV) ||
             (GetWindowLongPtrW(GetWindow(icons_, GW_HWNDPREV), GWL_EXSTYLE) & WS_EX_TOPMOST))))
            flags |= SWP_NOZORDER;
        // A lower-integrity process cannot insert a window relative to a
        // higher-integrity or protected one: the ceiling or anchor here can be
        // such a window (a system overlay right above the desktop), and the
        // refused call would leave the Dock hidden. Retry against the desktop
        // host, then show it without a z-order request.
        desktop_level::RequestPlacement(icons_,anchor,flags,host);
    }
    {
        desktop_level::PlacementScope placement(bar_);
        SetWindowPos(bar_, icons_, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
    }
    desktop_level::KeepOwnedGlassBelow(bar_);
    // A Z-order insert can be refused or raced by Explorer while the desktop is
    // raised. Verify the finished pair is not sitting above an application:
    // if an ordinary app lies between the Dock and the desktop host, retry
    // once directly above the host (below every application).
    if (host && desktop_level::DesktopForeground(host)) {
        DWORD shellPid = 0;
        GetWindowThreadProcessId(GetShellWindow(), &shellPid);
        bool appBelow = false;
        for (HWND below = NextVisible(icons_); below && below != host; below = NextVisible(below)) {
            if (desktop_level::InDesktopLayer(below) || OwnOverlay(below) ||
                ShellDesktop(below, host, shellPid) || desktop_level::NotificationSink(below)) continue;
            const auto ex = static_cast<DWORD>(GetWindowLongPtrW(below, GWL_EXSTYLE));
            if (ex & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)) continue;
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(below, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
            if (IsWindowVisible(below) && !IsIconic(below)) { appBelow = true; break; }
        }
        if (appBelow) {
            {
                desktop_level::PlacementScope placement(icons_);
                desktop_level::RequestPlacement(icons_, host, Flags | SWP_SHOWWINDOW, host);
            }
            {
                desktop_level::PlacementScope placement(bar_);
                SetWindowPos(bar_, icons_, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
            }
            desktop_level::KeepOwnedGlassBelow(bar_);
        }
    }
}
bool DockDesktopLayer::Summon(bool allowFullscreen) {
    if (!icons_ || !bar_) return false;
    if (summon_.requested) EndSummon(false);
    const bool startedOnDesktop = desktop_level::DesktopShownNow();
    const bool fullscreenTarget = FullscreenProtected(bar_);
    if (allowFullscreen) {
        if (!window_layer::SetFullscreenBypass(icons_, true)) return false;
        if (!window_layer::SetFullscreenBypass(bar_, true)) {
            window_layer::SetFullscreenBypass(icons_, false);
            return false;
        }
    } else if (fullscreenTarget) {
        return false;
    }
    const HWND foreground = GetForegroundWindow();
    summon_ = {true, allowFullscreen, startedOnDesktop,
               allowFullscreen && fullscreenTarget && ForeignForeground(foreground) ? foreground : nullptr};
    state_ = Presentation::Summoned;
    EndLowering();
    KillTimer(icons_, FallbackTimer);
    if (!PlaceSummoned()) { EndSummon(false); return false; }
    if (summon_.returnForeground) TakeOwnForeground(icons_);
    return true;
}
void DockDesktopLayer::Restore(bool place) {
    EndSummon(false);
    if (place) Place();
}
}  // namespace lume::platform::windows
