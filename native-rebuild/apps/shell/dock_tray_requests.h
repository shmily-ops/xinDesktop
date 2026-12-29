#pragma once
#include "platform/windows/control_center/system_controls.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace lume::shell {
// One Explorer overflow is shared by the Dock and the status strip on every
// screen. Serialize Shell work, but let the UI replace or cancel its destination.
class DockTrayRequests {
    using Placement = platform::windows::control_center::TrayPlacement;
    struct Target {
        HWND owner;
        bool strip;
        RECT icon;
        POINT anchor;
        Placement placement;
        bool SameButton(const Target& other) const {
            // Magnification and running-app changes can move the icon mid-click.
            return owner == other.owner && strip == other.strip;
        }
    };
    struct State {
        std::mutex mutex;
        std::atomic_uint64_t revision{0};
        std::optional<Target> wanted;
        HWND panel = nullptr;
        bool running = false;
    };
    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::optional<Target> dismissed_;
    DWORD dismissedAt_ = 0;

    // No Dock, HWND callbacks or session lifetime captured by the worker.
    static void Run(const std::shared_ptr<State>& state) {
        using namespace platform::windows::control_center;
        std::unique_lock lock(state->mutex);
        for (;;) {
            const auto revision = state->revision.load();
            const auto target = state->wanted;
            const auto panel = state->panel;
            lock.unlock();
            HWND opened = nullptr;
            try {
                const auto cancelled = [&] { return state->revision.load() != revision; };
                if (target) {
                    if (!cancelled() && OpenTrayOverflow(target->anchor, target->placement, cancelled))
                        opened = VisibleTrayOverflow();
                } else if (panel && !cancelled()) {
                    CloseTrayOverflow(panel);
                }
            } catch (...) {
                platform::windows::diag::Log("dock-notification-area", "Explorer request failed");
            }
            lock.lock();
            // If cancellation raced the final placement, the next iteration
            // closes precisely that panel or moves it to the newest target.
            const bool superseded = state->revision.load() != revision;
            if (opened || !target || !superseded) state->panel = opened;
            if (superseded) continue;
            if (!opened) state->wanted.reset();
            state->running = false;
            return;
        }
    }
    // Called under the state lock when the latest destination changes.
    // An existing worker will see the new revision before going idle.
    bool Schedule() {
        ++state_->revision;
        return !std::exchange(state_->running, true);
    }
    void Start() {
        try {
            std::thread(Run, state_).detach();
        } catch (...) {
            std::lock_guard lock(state_->mutex);
            state_->running = false;
            state_->wanted.reset();
            platform::windows::diag::Log("dock-notification-area", "Unable to start Explorer request");
        }
    }
public:
    void Toggle(HWND owner, bool strip, RECT icon, POINT anchor, Placement placement,
                const std::function<void()>& beforeOpen) {
        const Target next{owner, strip, icon, anchor, placement};
        // Explorer can dismiss on button-down, before Dock activation on up.
        const auto dismissed = std::exchange(dismissed_, {});
        if (dismissed && dismissed->SameButton(next) && GetTickCount() - dismissedAt_ < 350) return;
        const auto visible = platform::windows::control_center::VisibleTrayOverflow();
        bool reveal, start;
        {
            std::lock_guard lock(state_->mutex);
            if (!state_->running && state_->panel != visible) {
                state_->panel = nullptr;
                state_->wanted.reset();
            }
            reveal = !state_->wanted && !visible;
            if (state_->wanted && state_->wanted->SameButton(next)) state_->wanted.reset();
            else state_->wanted = next;
            start = Schedule();
        }
        if (reveal && beforeOpen) beforeOpen();
        if (start) Start();
    }
    void Hidden(HWND window, DWORD time) {
        std::lock_guard lock(state_->mutex);
        if (state_->panel != window || state_->running || !state_->wanted || IsWindowVisible(window)) return;
        POINT point{};
        if (GetCursorPos(&point) && PtInRect(&state_->wanted->icon, point)) {
            dismissed_ = state_->wanted;
            dismissedAt_ = time;
        }
        state_->panel = nullptr;
        state_->wanted.reset();
    }
    void Cancel() {
        dismissed_.reset();
        {
            std::lock_guard lock(state_->mutex);
            if (!state_->wanted) return;
            state_->wanted.reset();
            if (!Schedule()) return;
        }
        Start();
    }
};
}
