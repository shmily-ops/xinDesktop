#pragma once
#include <windows.h>
#include <cstdint>
#include "platform/windows/dock/vblank_clock.h"

namespace lume::platform::windows {
// Posts `message` to `window` once per refresh of the display the window is on
// (that output's vblank) while running, so animations step in time with the
// screen instead of a 15.6 ms timer. DwmFlush is only the fallback: with mixed
// refresh rates it follows the fastest monitor, so a window on a 60 Hz screen
// next to a 180 Hz one stepped about three times per shown frame, unevenly. At
// most one frame message is outstanding; the window calls Consumed() when it
// handles it. Pause() is cheap; the shared VBlankClock stops waiting for this
// clock as soon as it has no other subscribers on the display.
//
// FrameClock is now only the per-window subscription: all waiting, output
// resolution and fallbacks live in VBlankClock (one worker per HMONITOR).
// Each Start() for a new target (or after Pause()) bumps the generation and
// delivers it in the message's wParam, so a frame still queued for a previous
// run can be recognised with Matches() and dropped. The worker keeps its own
// shared_ptr to the state, so destroying a FrameClock never blocks the UI
// thread on a stalled display.
class FrameClock final {
public:
    FrameClock() = default;
    FrameClock(const FrameClock&) = delete;
    FrameClock& operator=(const FrameClock&) = delete;
    ~FrameClock() { Pause(); }
    void Start(HWND window, UINT message) {
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->active.load(std::memory_order_acquire) &&
            state_->window == window && state_->message == message) return;
        if (subscribed_) {
            VBlankClock::Instance().Unsubscribe(subscription_);
            subscription_ = {};
            subscribed_ = false;
        }
        const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
        state_->window = window;
        state_->message = message;
        state_->active.store(true, std::memory_order_release);
        // A queued frame may belong to the previous target window. Start a
        // new generation and clear the latch so a destroyed target can
        // never leave the next target waiting forever. Clear the previous
        // vblank too: the first frame must be anchored to this run's
        // refresh, not to a timestamp from an earlier animation.
        state_->pending.store(false, std::memory_order_release);
        state_->lastVBlank.store(0, std::memory_order_release);
        const std::uint64_t generation = state_->generation.fetch_add(1, std::memory_order_acq_rel) + 1;
        subscription_ = VBlankClock::Instance().Subscribe(monitor, window, message, generation, state_);
        subscribed_ = true;
    }
    void Pause() {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->active.store(false, std::memory_order_release);
        state_->pending.store(false, std::memory_order_release);
        if (subscribed_) {
            VBlankClock::Instance().Unsubscribe(subscription_);
            subscription_ = {};
            subscribed_ = false;
        }
    }
    void Consumed() { state_->pending.store(false, std::memory_order_release); }
    // True when `generation` (the message's wParam) belongs to the current run.
    bool Matches(std::uint64_t generation) const {
        return generation == state_->generation.load(std::memory_order_acquire);
    }
    bool Running() const { return state_->active.load(std::memory_order_acquire); }
    // QueryPerformanceCounter value of the last vblank of the window's display
    // the clock waited for; 0 before the first one, or while only DwmFlush works.
    std::int64_t LastVBlank() const { return state_->lastVBlank.load(std::memory_order_acquire); }
private:
    std::shared_ptr<VBlankClockState> state_ = std::make_shared<VBlankClockState>();
    VBlankClock::Subscription subscription_{};
    bool subscribed_ = false;
};
}  // namespace lume::platform::windows
