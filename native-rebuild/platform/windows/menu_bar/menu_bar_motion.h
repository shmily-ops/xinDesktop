#pragma once
#include <algorithm>

namespace lume::platform::windows::menu_bar_motion {
inline constexpr int OpenMs = 210;
inline constexpr int CloseMs = 135;
struct Frame { float scale, opacity; };

// MotionValue already supplies a cubic ease-out. Bring the text up to full
// opacity just before the anchored panel settles into its final footprint.
inline Frame Sample(float progress) noexcept {
    const float p = std::clamp(progress, 0.f, 1.f);
    return {1.f - .22f * (1.f - p), std::min(1.f, p * 1.23f)};
}
} // namespace lume::platform::windows::menu_bar_motion
