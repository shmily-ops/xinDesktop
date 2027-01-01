#pragma once

#include "core/dynamic_island/island_model.h"
#include <memory>
#include <string>
#include <string_view>

namespace lume::platform::windows {

// Convert a line-timed LRC payload into display cues. The returned shared
// pointer is never null; it is empty when the track has no usable timed lines.
dynamic_island::LyricCues LyricCuesFromLrc(std::string_view lrc, double duration);

// Shared, process-cached lyric lookup for external players. Lookups run on a
// background thread pool; Read never blocks and returns null while pending.
class LyricsReader {
public:
    LyricsReader();
    ~LyricsReader();
    LyricsReader(const LyricsReader&) = delete;
    LyricsReader& operator=(const LyricsReader&) = delete;
    LyricsReader(LyricsReader&&) noexcept = default;
    LyricsReader& operator=(LyricsReader&&) noexcept = default;
    dynamic_island::LyricCues Read(std::wstring_view title, std::wstring_view artist,
        double duration, std::string_view app);

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace lume::platform::windows
