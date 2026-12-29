#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace lume::platform::windows {

struct MediaTimelineLabels {
    std::wstring elapsed, remaining;
};

// A slider's 0..100 range is not a 100-second recording. Use one rounded
// sample for both labels so they always add up to exactly 100%.
inline MediaTimelineLabels TimelineLabels(bool percentage, bool known, double position, double duration) {
    if (percentage) {
        if (!known || duration != 100 || !std::isfinite(position)) return {L"--%", L"--%"};
        const auto percent = std::lround(std::clamp(position, 0., 100.));
        return {std::to_wstring(percent) + L"%", L"-" + std::to_wstring(100 - percent) + L"%"};
    }
    const auto time = [](double seconds) {
        const auto total = static_cast<unsigned>(std::clamp(seconds, 0., 1e9));
        const auto tail = total % 60;
        return std::to_wstring(total / 60) + L":" + (tail < 10 ? L"0" : L"") + std::to_wstring(tail);
    };
    return {known ? time(position) : L"--:--",
            duration <= 0 ? L"--:--" : known ? L"-" + time(duration - position) : time(duration)};
}

} // namespace lume::platform::windows
