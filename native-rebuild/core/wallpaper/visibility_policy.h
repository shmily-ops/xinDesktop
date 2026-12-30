#pragma once
#include <algorithm>
#include <vector>

namespace lume::wallpaper {
// Windows arrive in Z order. Subtract opaque rectangles from the visible
// desktop, not whole tiles: even a narrow uncovered strip can show motion.
template<class Rect, class Windows>
bool FullyCovered(const Rect& display, const Windows& windows, bool desktopForeground) {
    if (desktopForeground || display.left >= display.right || display.top >= display.bottom) return false;
  // Reuse thread-local scratch buffers: this check runs on every occlusion
  // polling tick and window change, so per-call vector allocations are avoidable.
  thread_local std::vector<Rect> visible;
  thread_local std::vector<Rect> next;
  visible.clear();
  next.clear();
  for (const auto& window : windows) {
        if (window.shellOverlay) continue;
        const auto& b = window.bounds;
        if (b.left >= display.right || b.right <= display.left || b.top >= display.bottom || b.bottom <= display.top) continue;
        if (window.desktop) break;
        if (b.left <= display.left && b.right >= display.right && b.top <= display.top && b.bottom >= display.bottom) return true;
        if (visible.empty()) visible.push_back(display);
        next.clear();
        for (const auto& r : visible) {
            const auto l = (std::max)(r.left, b.left), t = (std::max)(r.top, b.top);
            const auto right = (std::min)(r.right, b.right), bottom = (std::min)(r.bottom, b.bottom);
            if (l >= right || t >= bottom) { next.push_back(r); continue; }
            if (r.top < t) next.push_back({r.left, r.top, r.right, t});
            if (bottom < r.bottom) next.push_back({r.left, bottom, r.right, r.bottom});
            if (r.left < l) next.push_back({r.left, t, l, bottom});
            if (right < r.right) next.push_back({right, t, r.right, bottom});
        }
        if (next.empty()) return true;
        // A pathological layout must not stall the player. Prefer playback
        // over a false pause when the visible region is too fragmented.
        if (next.size() > 512) return false;
        visible.swap(next);
    }
    return false;
}

constexpr bool PauseAfterUnlock(bool suppressed, bool unlocked, bool resumeOnUnlock) {
    return unlocked ? !resumeOnUnlock : suppressed;
}
constexpr bool PlaybackPaused(bool manual, bool system) { return manual || system; }
// Steady-state heartbeat. The actor is woken immediately by foreground,
// window lifecycle/geometry/cloak and desktop-switch events, by session/power
// notifications, and by WM_DISPLAYCHANGE/TaskbarCreated; this deadline only
// backs up events the shell does not deliver (for example a stuck player).
constexpr unsigned PollDelayMs(bool inactive, bool waitingForDesktop, unsigned retryMs) {
    return waitingForDesktop ? retryMs : inactive ? 10000u : 2000u;
}
} // namespace lume::wallpaper
