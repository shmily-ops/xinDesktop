#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace lume::platform::windows {
struct MediaTimelineReading {
    double position = 0, duration = 0;
    bool known = false;
};

// SMTC's default timestamp is the Windows epoch, not the start of a song.
// Total length alone does not make that an advancing playback timeline.
inline MediaTimelineReading ReadMediaTimeline(double duration, double position,
    double timestampAge, bool timestampPresent, bool playing, double rate = 1) {
    MediaTimelineReading result;
    if (std::isfinite(duration) && duration > 0 && duration <= 604800) result.duration = duration;
    if (!timestampPresent || !std::isfinite(timestampAge) || timestampAge < -1 ||
        !std::isfinite(position) || position < 0 || position > 604800) return result;
    if (playing && std::isfinite(rate) && rate >= 0) position += (std::max)(0.0, timestampAge) * rate;
    if (!std::isfinite(position) || position > 604800) return result;
    result.position = result.duration > 0 ? (std::min)(position, result.duration) : position;
    result.known = true;
    return result;
}

// The time pair in a player's transport bar, never a lone playlist duration.
inline int PlayerClock(std::wstring_view value) {
    constexpr auto blanks = L" \t\u00a0\u3000";
    const auto first = value.find_first_not_of(blanks);
    if (first == value.npos) return -1;
    value = value.substr(first, value.find_last_not_of(blanks) - first + 1);
    int total = 0, part = 0, digits = 0, separators = 0;
    for (wchar_t c : value) {
        if (c >= L'0' && c <= L'9' && digits < 3) {
            part = part * 10 + (c - L'0');
            ++digits;
        } else if (c == L':' && digits && separators < 2 && (!separators || (digits == 2 && part < 60))) {
            total = total * 60 + part;
            ++separators;
            part = digits = 0;
        } else return -1;
    }
    return separators && digits == 2 && part < 60 ? total * 60 + part : -1;
}
inline MediaTimelineReading PlayerClocks(std::wstring_view elapsed, std::wstring_view length = {}) {
    if (length.empty()) {
        const auto split = elapsed.find_first_of(L"/／|｜");
        if (split == elapsed.npos) return {};
        length = elapsed.substr(split + 1);
        elapsed = elapsed.substr(0, split);
    }
    const int position = PlayerClock(elapsed), duration = PlayerClock(length);
    if (position < 0 || duration <= 0 || position > duration || duration > 604800) return {};
    return {static_cast<double>(position), static_cast<double>(duration), true};
}

// Require a named transport slider whose value agrees with the clock. Its
// units can be seconds, milliseconds, percent or a normalized fraction.
inline bool PlayerSliderName(std::wstring_view label) {
    return label == L"进度条" || label == L"進度條" || label == L"seek" || label == L"seek bar" ||
        label == L"播放进度" || label == L"播放進度" || label == L"歌曲进度" || label == L"歌曲進度" ||
        label == L"播放进度条" || label == L"播放進度條" || label == L"歌曲进度条" || label == L"歌曲進度條" ||
        label == L"playback position" || label == L"playback progress";
}
inline std::optional<double> PlayerSliderValue(std::wstring_view label, bool writable,
    double low, double high, double current, MediaTimelineReading time, double seconds) {
    if (!writable || !time.known || !(time.duration > 0) || !std::isfinite(seconds) ||
        seconds < 0 || seconds > time.duration || !std::isfinite(low) || !std::isfinite(high) ||
        !std::isfinite(current) || !(high > low) || current < low || current > high ||
        !std::isfinite(high - low)) return {};
    if (!PlayerSliderName(label)) return {};
    const double measured = (current - low) / (high - low) * time.duration;
    if (std::abs(measured - time.position) > 2) return {};
    return low + (seconds / time.duration) * (high - low);
}
}
