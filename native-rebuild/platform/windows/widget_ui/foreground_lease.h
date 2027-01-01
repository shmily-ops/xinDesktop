#pragma once
#include <windows.h>

namespace lume::platform::windows {
// DeskGlaze-style foreground ownership for an overlay panel. Acquire()
// remembers the foreign application that owned the foreground, then activates
// our panel. Release() returns focus only while our panel still owns it, so a
// user who switched elsewhere never gets focus stolen back.
struct ForegroundLease final {
    // RAII: leaving scope always hands focus back when this lease still owns
    // it, so an early return cannot strand foreground ownership. Release() and
    // Reset() are idempotent, so existing explicit calls remain harmless.
    ~ForegroundLease() { Release(); }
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

    // For modal popups and dialogs that should also hand focus back to a
    // window owned by this process (normally the settings window). The
    // optional exclude skips a passive overlay that cannot own focus.
    void RecordForeground(HWND window, HWND exclude = nullptr) {
        if (!window || !IsWindow(window)) return;
        const HWND front = RestorableForeground(GetForegroundWindow(), window, exclude);
        if (owner != window) {
            owner = window;
            previous = front;
        } else if (front) {
            previous = front;
        }
    }

    void Activate() {
        if (owner && IsWindow(owner)) TakeForeground(owner);
    }

    void Acquire(HWND window) {
        Record(window);
        Activate();
    }

    // Single activation primitive for handing foreground to an overlay or
    // restoring an application window. Returns whether ownership was obtained.
    static bool TakeForeground(HWND window) {
        if (!window || !IsWindow(window)) return false;
        if (GetForegroundWindow() == window) {
            SetFocus(window);
            return true;
        }
        SetForegroundWindow(window);
        if (GetForegroundWindow() == window) {
            SetFocus(window);
            return true;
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
        if (GetForegroundWindow() == window) {
            SetFocus(window);
            return true;
        }
        return false;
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
    static HWND RestorableForeground(HWND window, HWND self, HWND exclude) {
        return window && window != self && window != exclude && window != GetDesktopWindow() &&
               IsWindowVisible(window) && !IsIconic(window) ? window : nullptr;
    }
    static HWND ForeignForeground(HWND window) {
        if (!RestorableForeground(window, nullptr, nullptr)) return nullptr;
        DWORD pid = 0;
        return GetWindowThreadProcessId(window, &pid) && pid && pid != GetCurrentProcessId()
               ? window : nullptr;
    }
};
}  // namespace lume::platform::windows
