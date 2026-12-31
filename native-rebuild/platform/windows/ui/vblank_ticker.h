#pragma once
#include "platform/windows/dock/frame_clock.h"
#include <commctrl.h>
#include <functional>
#include <utility>

namespace lume::platform::windows {
// A reusable per-window animation ticker driven by the window's display vblank.
// It installs a small subclass that intercepts its private message and invokes
// `tick`. This lets existing modal/popup animation loops replace 15/16 ms
// SetTimer callbacks without touching their window procedure or their modal
// message loop.
class VBlankTicker final {
public:
    VBlankTicker() = default;
    VBlankTicker(const VBlankTicker&) = delete;
    VBlankTicker& operator=(const VBlankTicker&) = delete;
    ~VBlankTicker() { Stop(); }

    // Starts or keeps running the callback for `window`. Calling it on every
    // frame is cheap: the FrameClock generation is preserved while the target
    // window stays the same.
    bool Run(HWND window, std::function<void()> tick) {
        if (!window) return false;
        if (window_ == window && running_) return true;
        Stop();
        window_ = window;
        tick_ = std::move(tick);
        if (!SetWindowSubclass(window_, &Proc, SubclassId,
                reinterpret_cast<DWORD_PTR>(this))) {
            tick_ = {};
            window_ = nullptr;
            return false;
        }
        subclassed_ = true;
        running_ = true;
        clock_.Start(window_, MessageId);
        return true;
    }

    void Pause() {
        if (!running_) return;
        clock_.Pause();
        running_ = false;
    }

    void Stop() {
        clock_.Pause();
        running_ = false;
        if (subclassed_ && window_ && IsWindow(window_))
            RemoveWindowSubclass(window_, &Proc, SubclassId);
        subclassed_ = false;
        window_ = nullptr;
        tick_ = {};
    }

    bool Running() const { return running_; }

private:
    static constexpr UINT MessageId = WM_APP + 0x5e7;
    static constexpr UINT_PTR SubclassId = 0x5642;

    static LRESULT CALLBACK Proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
        UINT_PTR, DWORD_PTR data) {
        auto* self = reinterpret_cast<VBlankTicker*>(data);
        if (message == MessageId && self) {
            // Drop frames still queued for a previous run (e.g. after the ticker
            // was stopped and restarted on another window) so they cannot step
            // the new animation ahead of its first vblank.
            if (self->running_ && self->clock_.Matches(static_cast<std::uint64_t>(wp))) {
                if (self->tick_) self->tick_();
                self->clock_.Consumed();
            }
            return 0;
        }
        if (message == WM_NCDESTROY && self) {
            // Comctl32 removes the subclass itself when the window dies. Do
            // not call RemoveWindowSubclass from inside DefSubclassProc here:
            // the owning C++ window wrapper may be destroyed by this message.
            self->clock_.Pause();
            self->running_ = false;
            self->subclassed_ = false;
            self->window_ = nullptr;
            self->tick_ = {};
        }
        return DefSubclassProc(hwnd, message, wp, lp);
    }

    FrameClock clock_;
    HWND window_ = nullptr;
    std::function<void()> tick_;
    bool subclassed_ = false;
    bool running_ = false;
};
}  // namespace lume::platform::windows
