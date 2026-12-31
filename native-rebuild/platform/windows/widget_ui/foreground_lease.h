#pragma once
#include <windows.h>

namespace lume::platform::windows {
// DeskGlaze-style foreground ownership for an overlay panel. Acquire()
// remembers the foreign application that owned the foreground, then activates
// our panel. Release() returns focus only while our panel still owns it, so a
// user who switched elsewhere never gets focus stolen back.
struct ForegroundLease final {
    HWND owner = nullptr;
    HWND previous = nullptr;

    void Record(HWND window) {
        if (!window || !IsWindow(window)) return;
        if (owner != window) {
            owner = window;
            previous = ForeignForeground(GetForegroundWindow());
        } else if (const HWND front = ForeignForeground(GetForegroundWindow())) {
            // Reopened during the close animation after another app took over.
            previous = front;
        }
    }

    void Activate() {
        if (owner && IsWindow(owner)) Take(owner);
    }

    void Acquire(HWND window) {
        Record(window);
        Activate();
    }

    void Release() {
        if (owner && previous && IsWindow(previous) && GetForegroundWindow() == owner) {
            // A game may minimize or hide itself on focus loss. Restore it
            // before handing foreground back so the original session resumes.
            if (IsIconic(previous)) ShowWindowAsync(previous, SW_RESTORE);
            else if (!IsWindowVisible(previous)) ShowWindowAsync(previous, SW_SHOWNOACTIVATE);
            SetForegroundWindow(previous);
        }
        Reset();
    }

    void Reset() { owner = nullptr; previous = nullptr; }

private:
    static HWND ForeignForeground(HWND window) {
        DWORD pid = 0;
        return window && window != GetDesktopWindow() && IsWindowVisible(window) && !IsIconic(window) &&
               GetWindowThreadProcessId(window, &pid) && pid && pid != GetCurrentProcessId()
               ? window : nullptr;
    }
    static void Take(HWND window) {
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
};
}  // namespace lume::platform::windows
