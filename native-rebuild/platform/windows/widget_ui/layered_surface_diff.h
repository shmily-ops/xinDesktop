#pragma once

#include <cstdint>
#include <cstring>
#include <algorithm>

namespace lume::platform::windows {

// Half-open pixel bounds; an empty rectangle has left >= right or top >= bottom.
struct PixelDirtyBounds {
    unsigned left = 0;
    unsigned top = 0;
    unsigned right = 0;
    unsigned bottom = 0;

    bool Empty() const { return left >= right || top >= bottom; }
};

// Compares one top-down row of the previous surface content with the new row
// and widens `bounds` only where the 32-bit pixels differ. Callers use this
// before overwriting the old row so unchanged transparent pixels never leave
// the compositor's update region.
inline bool AccumulateDirtyRow(PixelDirtyBounds& bounds,
                               const std::uint32_t* previousRow,
                               const std::uint32_t* nextRow,
                               unsigned width, unsigned y) {
    if (!width || !previousRow || !nextRow) return false;
    if (std::memcmp(previousRow, nextRow, static_cast<std::size_t>(width) * 4) == 0)
        return false;
    unsigned first = 0;
    while (first < width && previousRow[first] == nextRow[first]) ++first;
    if (first == width) return false;
    unsigned last = width;
    while (last > first + 1 && previousRow[last - 1] == nextRow[last - 1]) --last;
    const bool wasEmpty = bounds.Empty();
    bounds.left = wasEmpty ? first : std::min(bounds.left, first);
    bounds.right = wasEmpty ? last : std::max(bounds.right, last);
    bounds.top = wasEmpty ? y : std::min(bounds.top, y);
    bounds.bottom = wasEmpty ? y + 1 : std::max(bounds.bottom, y + 1);
    return true;
}

}  // namespace lume::platform::windows
