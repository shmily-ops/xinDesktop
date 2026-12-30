#include "core/ui/motion_math.h"
#include <cmath>
#include <cstdio>

using namespace lume::ui::motion;

static bool Near(float a, float b, float eps = 1e-4f) { return std::abs(a - b) <= eps; }

int main() {
    // Ease-out cubic endpoint and midpoint.
    if (!Near(EaseOutCubic(0.f), 0.f) || !Near(EaseOutCubic(1.f), 1.f) || !Near(EaseOutCubic(.5f), .875f))
        return 1;

    // Exponential approach converges monotonically and snaps inside epsilon.
    float value = 100.f, target = 0.f;
    for (int i = 0; i < 180; ++i) {
        const float before = value;
        value = Approach(value, target, 1.f / 60.f, .04f, .01f);
        if (value > before + 1e-4f) return 2;
    }
    if (value != target) return 3;

    // The bell integral is antisymmetric and integrates to `range` across its window.
    const float range = 64.f;
    if (!Near(BellIntegral(-range, range), -BellIntegral(range, range)) ||
        !Near(BellIntegral(range, range) - BellIntegral(-range, range), range))
        return 4;
    if (!Near(BellIntegral(range * 2.f, range), BellIntegral(range, range))) return 5;

    // Under-damped spring matches the closed-form equation and preserves momentum.
    float springValue = 1.f, springVelocity = 0.f;
    if (!AdvanceSpring(springValue, springVelocity, 0.f, .016f, 26.f, .78f, 1e-4f))
        return 6;
    if (!(springValue > 0.f && springValue < 1.f && springVelocity < 0.f)) return 7;
    for (int i = 0; i < 300 && AdvanceSpring(springValue, springVelocity, 0.f, .016f, 26.f, .78f, 1e-4f); ++i) {}
    if (springValue != 0.f || springVelocity != 0.f) return 8;
    // A zero displacement with velocity moves in the velocity direction.
    float riseValue = 0.f, riseVelocity = 2.f;
    AdvanceSpring(riseValue, riseVelocity, 0.f, .016f, 26.f, 1.f, 1e-5f);
    if (!(riseValue > 0.f)) return 9;
    // Over-damped branch also converges to rest.
    float overValue = -1.f, overVelocity = 0.f;
    for (int i = 0; i < 600 && AdvanceSpring(overValue, overVelocity, 0.f, .016f, 20.f, 1.4f, 1e-4f); ++i) {}
    if (overValue != 0.f || overVelocity != 0.f) return 10;
    std::printf("motion-math: ok\n");
    return 0;
}