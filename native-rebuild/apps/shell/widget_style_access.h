#pragma once

namespace lume::shell {
// Both the settings gallery and the island map their styles to desktop IDs.
inline constexpr bool MemberClockStyle(int style) noexcept {
    return style == 13 || style == 14; // Gradient, day progress
}

// The record-player styles (vinyl / wide vinyl) are free for everyone: the
// account/membership module is no longer part of the build, and locking the
// card behind it left the styles selectable but silently rejected.
inline constexpr bool MemberMusicStyle(int) noexcept {
    return false;
}
}
