#pragma once

#include <algorithm>
#include <cmath>

namespace lume::ui {

// Shared motion math used by native surfaces. All helpers are pure, bounded,
// and keep velocity continuous when a target changes mid-flight.
namespace motion {

inline float EaseOutCubic(float t) noexcept {
    t = std::clamp(t, 0.f, 1.f);
    const float remaining = 1.f - t;
    return 1.f - remaining * remaining * remaining;
}

// Exponential approach with a completion epsilon. The caller chooses the time
// constant; a zero/non-finite step leaves the value untouched.
inline float Approach(float value, float target, float dt, float tau, float epsilon) noexcept {
    if (!(tau > 0.f) || !(dt > 0.f) || !std::isfinite(dt)) return value;
    const float next = target + (value - target) * std::exp(-dt / tau);
    return std::abs(next - target) < epsilon ? target : next;
}

// Integral of the raised-cosine bell over [-range, range]. The derivative is
// 0.5 + 0.5*cos(pi*t/range), so a window of width `range` spreads a Dock's
// magnification without changing the resting slots outside it.
inline float BellIntegral(float t, float range) noexcept {
    if (!(range > 0.f) || !std::isfinite(t)) return 0.f;
    constexpr float kPi = 3.14159265358979323846f;
    t = std::clamp(t, -range, range);
    return 0.5f * t + range / (2.f * kPi) * std::sin(kPi * t / range);
}

// Exact closed-form integration of x'' + 2*zeta*omega*x' + omega^2*(x-target)=0.
// Handles under-, critically, and over-damped cases. Returns false and snaps
// to rest once both displacement and velocity are within epsilon.
inline bool AdvanceSpring(float& value, float& velocity, float target, float dt,
                          float omega, float zeta, float epsilon) noexcept {
    if (!std::isfinite(dt) || dt <= 0.f || !(omega > 0.f) || !(zeta > 0.f)) {
        return std::abs(value - target) > epsilon || std::abs(velocity) > epsilon * omega;
    }
    const float displacement = value - target;
    const float initialVelocity = velocity;
    if (zeta < 1.f) {
        const float decay = zeta * omega;
        const float damped = omega * std::sqrt(1.f - zeta * zeta);
        const float attenuation = std::exp(-decay * dt);
        const float cosine = std::cos(damped * dt);
        const float sine = std::sin(damped * dt);
        value = target + attenuation * (displacement * cosine +
                (initialVelocity + decay * displacement) * sine / damped);
        velocity = attenuation * (initialVelocity * cosine -
                (decay * initialVelocity + omega * omega * displacement) * sine / damped);
    } else if (zeta == 1.f) {
        const float attenuation = std::exp(-omega * dt);
        const float c2 = initialVelocity + omega * displacement;
        value = target + attenuation * (displacement + c2 * dt);
        velocity = attenuation * (c2 - omega * (displacement + c2 * dt));
    } else {
        const float root = omega * std::sqrt(zeta * zeta - 1.f);
        const float first = -zeta * omega + root;
        const float second = -zeta * omega - root;
        const float c2 = (initialVelocity - first * displacement) / (second - first);
        const float c1 = displacement - c2;
        const float e1 = std::exp(first * dt);
        const float e2 = std::exp(second * dt);
        value = target + c1 * e1 + c2 * e2;
        velocity = c1 * first * e1 + c2 * second * e2;
    }
    if (std::abs(value - target) <= epsilon && std::abs(velocity) <= epsilon * omega) {
        value = target;
        velocity = 0.f;
        return false;
    }
    return true;
}

}  // namespace motion
}  // namespace lume::ui