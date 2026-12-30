#pragma once
#include <algorithm>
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
        const float t = std::clamp(progress, 0.0f, 1.0f);
        // Cubic Hermite with the incoming velocity as the start tangent and
        // rest at the target. With the resting tangent (3 * distance) this is
        // exactly the original ease-out cubic.
        const float t2 = t * t, t3 = t2 * t;
        const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
        const float h10 = t3 - 2.0f * t2 + t;
        const float h01 = -2.0f * t3 + 3.0f * t2;
        return h00 * from_ + h10 * slope_ + h01 * target_;
    }
    float Velocity(TimePoint now) const {
        if (!Active(now)) return 0.0f;
        const auto elapsed = std::chrono::duration<float>(now - started_).count();
        if (elapsed <= 0.0f) return 0.0f;
        const auto seconds = std::chrono::duration<float>(duration_).count();
        const float t = std::clamp(elapsed / seconds, 0.0f, 1.0f);
        const float t2 = t * t;
        const float derivative =
            (6.0f * t2 - 6.0f * t) * from_ +
            (3.0f * t2 - 4.0f * t + 1.0f) * slope_ +
            (-6.0f * t2 + 6.0f * t) * target_;
        return derivative / seconds;
    }
    void Retarget(float target, TimePoint now, Duration duration) {
        if (!initialized_ || duration.count() <= 0) {
            Snap(target);
            return;
        }
        if (target == target_) return;
        const bool continuing = Active(now) && now > started_;
        const float current = Value(now);
        if (std::abs(target - current) < 0.0001f) {
            Snap(target);
            return;
        }
        const float seconds = std::chrono::duration<float>(duration).count();
        const float distance = target - current;
        float tangent = 3.0f * distance;
        if (continuing) {
            // Keep the on-screen velocity on interruption without letting a
            // large reversal produce an unbounded overshoot on a fixed-duration
            // curve. The range covers natural ease-out and a slight wind-up.
            const float normalized = Velocity(now) * seconds / distance;
            tangent = std::clamp(normalized, -1.0f, 3.0f) * distance;
        }
        from_ = current;
        target_ = target;
        started_ = now;
        duration_ = duration;
        slope_ = tangent;
    }
    void Snap(float value) {
        initialized_ = true;
        from_ = target_ = value;
        duration_ = Duration::zero();
        slope_ = 0.0f;
    }

private:
    float from_ = 0.0f, target_ = 0.0f, slope_ = 0.0f;
    TimePoint started_{};
    Duration duration_{0};
    bool initialized_ = false;
};
}
