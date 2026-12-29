#pragma once

#include "apps/settings-shell/ui/motion.h"
#include <windows.h>
#include <algorithm>
#include <cmath>

namespace lume::remake {

// A temporary enlargement of the normal settings window. The shell owns the
// animation timer; Windows still owns minimized and maximized placement.
class WallpaperWindow final {
public:
    bool Moving() const { return moving_ && !interactive_; }
    bool Applying() const { return applying_; }
    LONG DestinationWidth() const { return Moving() ? Width(to_) : 0; }
    SIZE GallerySize(HWND window) const {
        RECT bounds{};
        GetWindowRect(window,&bounds);
        if (wallpaper_ && Moving()) bounds=to_;
        else if (!wallpaper_ && Normal(window)) {
            MONITORINFO info{sizeof(info)};
            if (GetMonitorInfoW(Monitor(window),&info))
                bounds=Expanded(saved_ ? original_ : bounds,info.rcWork,GetDpiForWindow(window));
        }
        return {Width(bounds),Height(bounds)};
    }

    void Set(HWND window, bool wallpaper, bool animate) {
        if (wallpaper_ == wallpaper) return; // including gallery <-> detail
        wallpaper_ = wallpaper;
        Begin(window, animate);
    }

    void Tick(HWND window) {
        if (!moving_ || applying_ || interactive_) return;
        if (!Normal(window)) { Suspend(); return; }
        const auto now = MotionValue::Clock::now();
        if (!progress_.Active(now)) { Finish(window); return; }
        const auto t = progress_.Value(now);
        const auto mix = [t](LONG a, LONG b) { return a + std::lround((b - a) * t); };
        Place(window, {mix(from_.left, to_.left), mix(from_.top, to_.top),
            mix(from_.right, to_.right), mix(from_.bottom, to_.bottom)});
    }

    void Finish(HWND window) {
        if (!moving_ || applying_ || interactive_) return;
        if (!Normal(window)) { Suspend(); return; }
        moving_ = false;
        Place(window, to_);
        if (!wallpaper_) saved_ = false;
    }

    // Observe messages before normal dispatch. SetWindowPos synchronously
    // delivers position/size messages, which aren't user edits.
    void OnMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (applying_ || (!saved_ && !suspended_)) return;
        switch (message) {
        case WM_ENTERSIZEMOVE:
            interactive_ = true;
            resizing_ = false;
            GetWindowRect(window, &beforeDrag_);
            break;
        case WM_SIZING:
            resizing_ = true;
            break;
        case WM_EXITSIZEMOVE: {
            interactive_ = false;
            RECT current{};
            if (!Normal(window) || !GetWindowRect(window, &current)) { Suspend(); break; }
            if (!EqualRect(&current, &beforeDrag_)) {
                if (resizing_) { Relinquish(); break; }
                Recenter(window, current);
            }
            if (moving_ || suspended_) Begin(window, false);
            break;
        }
        case WM_DPICHANGED:
            // The host applies the suggested bounds after this message.
            dpiChange_ = true;
            break;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (message == WM_DISPLAYCHANGE || wParam == SPI_SETWORKAREA) {
                workChange_ = true;
                if (!Normal(window) || interactive_) { Suspend(); break; }
                Begin(window, false);
            }
            break;
        case WM_CANCELMODE:
            if (!interactive_) Finish(window);
            break;
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED || wParam == SIZE_MAXIMIZED) Suspend();
            break;
        case WM_WINDOWPOSCHANGED: {
            const auto flags = reinterpret_cast<const WINDOWPOS*>(lParam)->flags;
            if ((flags & SWP_HIDEWINDOW) || !Normal(window)) { Suspend(); break; }
            if (interactive_) break;
            RECT current{};
            if (!GetWindowRect(window, &current)) break;
            if (dpiChange_ || (saved_ && Monitor(window) != monitor_)) {
                Recenter(window, current);
                Begin(window, false);
            } else if (suspended_) {
                Begin(window, false);
            } else if (saved_ && !EqualRect(&current, &last_)) {
                // Shell moves (including Win+Shift+Arrow) can bypass the drag
                // loop. A snap/resize overrides the temporary enlargement.
                if (Width(current) != Width(last_) || Height(current) != Height(last_)) Relinquish();
                else {
                    Recenter(window, current);
                    if (moving_) Begin(window, false);
                }
            }
            break;
        }
        }
    }

private:
    static bool Normal(HWND window) {
        return IsWindowVisible(window) && !IsIconic(window) && !IsZoomed(window);
    }
    static HMONITOR Monitor(HWND window) { return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST); }
    static LONG Width(RECT r) { return r.right - r.left; }
    static LONG Height(RECT r) { return r.bottom - r.top; }
    static RECT Centered(RECT anchor, LONG width, LONG height, RECT work) {
        const auto x = std::clamp(anchor.left + (Width(anchor) - width) / 2,
            work.left, std::max(work.left, work.right - width));
        const auto y = std::clamp(anchor.top + (Height(anchor) - height) / 2,
            work.top, std::max(work.top, work.bottom - height));
        return {x, y, x + width, y + height};
    }
    static RECT Expanded(RECT base, RECT work, UINT dpi) {
        const auto inset = MulDiv(18, dpi, 96);
        const auto scale = std::min({dpi / 96.f, (Width(work) - 2 * inset) / 1152.f,
            (Height(work) - 2 * inset) / 708.f});
        const auto width = std::max(Width(base), std::lround(1152.f * scale));
        const auto height = std::max(Height(base), std::lround(708.f * scale));
        if (width == Width(base) && height == Height(base)) return base;
        if (Width(work) - width >= 2 * inset) { work.left += inset; work.right -= inset; }
        if (Height(work) - height >= 2 * inset) { work.top += inset; work.bottom -= inset; }
        return Centered(base, width, height, work);
    }
    void Suspend() {
        moving_ = false;
        suspended_ = true;
    }
    void Relinquish() {
        moving_ = saved_ = suspended_ = dpiChange_ = workChange_ = false;
    }
    void Recenter(HWND window, RECT current) {
        dpiChange_ = false;
        if (!saved_) return;
        MONITORINFO info{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(Monitor(window), &info)) { Relinquish(); return; }
        const auto dpi = GetDpiForWindow(window);
        const auto work = info.rcWork;
        original_ = Centered(current, std::min<LONG>(Width(work), MulDiv(Width(original_), dpi, dpi_)),
            std::min<LONG>(Height(work), MulDiv(Height(original_), dpi, dpi_)), work);
        dpi_ = dpi;
        monitor_ = Monitor(window);
        last_ = current;
    }
    void Begin(HWND window, bool animate) {
        if (interactive_ || !Normal(window)) { Suspend(); return; }
        suspended_ = false;
        if (!wallpaper_ && !saved_) return;
        MONITORINFO info{sizeof(MONITORINFO)};
        if (!GetWindowRect(window, &from_) || !GetMonitorInfoW(Monitor(window), &info)) {
            Relinquish();
            return;
        }
        if (!saved_) {
            original_ = from_;
            dpi_ = GetDpiForWindow(window);
            monitor_ = Monitor(window);
            saved_ = true;
        } else if (workChange_) {
            // Another monitor's display settings may change without moving us.
            // Preserve the true pre-gallery anchor, not a clamped gallery center.
            if (Monitor(window) != monitor_ || GetDpiForWindow(window) != dpi_) Recenter(window, from_);
            else original_ = Centered(original_, std::min(Width(original_), Width(info.rcWork)),
                std::min(Height(original_), Height(info.rcWork)), info.rcWork);
        }
        workChange_ = false;
        last_ = from_;
        to_ = wallpaper_ ? Expanded(original_, info.rcWork, dpi_) : original_;
        moving_ = true;
        if (!animate || EqualRect(&from_, &to_)) { Finish(window); return; }
        progress_.Snap(0.f);
        progress_.Retarget(1.f, MotionValue::Clock::now(), MotionValue::Duration(wallpaper_ ? 270 : 225));
    }
    void Place(HWND window, RECT bounds) {
        if (EqualRect(&last_, &bounds)) return;
        applying_ = true;
        const bool placed = SetWindowPos(window, nullptr, bounds.left, bounds.top, Width(bounds), Height(bounds),
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER) != FALSE;
        applying_ = false;
        if (!placed || !GetWindowRect(window, &last_)) Relinquish();
    }

    MotionValue progress_;
    RECT original_{}, from_{}, to_{}, last_{}, beforeDrag_{};
    HMONITOR monitor_ = nullptr;
    UINT dpi_ = 96;
    bool wallpaper_ = false, saved_ = false, moving_ = false, applying_ = false;
    bool interactive_ = false, resizing_ = false, suspended_ = false, dpiChange_ = false, workChange_ = false;
};
}
