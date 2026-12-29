#pragma once
#include <chrono>
#include <cmath>

namespace lume::ui {
// A sampled animation owns no timer. Retargeting starts at the value currently
// on screen, and repeated requests for the same target leave its timing intact.
class MotionValue final {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Duration = std::chrono::milliseconds;

    MotionValue() = default;
    explicit MotionValue(float value) { Snap(value); }

    bool Initialized() const { return initialized_; }
    float Target() const { return target_; }
    bool Active(TimePoint now) const {
        return initialized_ && duration_.count() > 0 && from_ != target_ &&
            now - started_ < duration_;
    }
    float Value(TimePoint now) const {
        if (!Active(now)) return target_;
        const auto elapsed = std::chrono::duration<float>(now - started_).count();
        const auto seconds = std::chrono::duration<float>(duration_).count();
        const float progress = elapsed <= 0.0f ? 0.0f : elapsed / seconds;
        const float remaining = 1.0f - progress;
        const float eased = 1.0f - remaining * remaining * remaining;
        return from_ + (target_ - from_) * eased;
    }
    void Retarget(float target, TimePoint now, Duration duration) {
        if (!initialized_ || duration.count() <= 0) {
            Snap(target);
            return;
        }
        if (target == target_) return;
        const float current = Value(now);
        if (std::abs(target - current) < 0.0001f) {
            Snap(target);
            return;
        }
        from_ = current;
        target_ = target;
        started_ = now;
        duration_ = duration;
    }
    void Snap(float value) {
        initialized_ = true;
        from_ = target_ = value;
        duration_ = Duration::zero();
    }

private:
    float from_ = 0.0f, target_ = 0.0f;
    TimePoint started_{};
    Duration duration_{0};
    bool initialized_ = false;
};
}
