#pragma once

namespace lume::shell {
// Both the settings gallery and the island map their styles to desktop IDs.
inline constexpr bool MemberClockStyle(int style) noexcept {
    return style == 13 || style == 14; // Gradient, day progress
}

inline constexpr bool MemberMusicStyle(int style) noexcept {
    return style == 2 || style == 3; // Vinyl, wide vinyl
}
}
