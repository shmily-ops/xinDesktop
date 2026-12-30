#include "platform/windows/widget_ui/layered_surface_diff.h"
#include <cstdint>
#include <cstdio>

using namespace lume::platform::windows;

int main() {
    std::uint32_t previous[4 * 3]{};
    std::uint32_t next[4 * 3]{};
    PixelDirtyBounds bounds{};
    if (!bounds.Empty()) return 1;

    // An identical row must leave the dirty bounds empty.
    if (AccumulateDirtyRow(bounds, previous, next, 4, 0) || !bounds.Empty()) return 2;

    // One changed pixel gives that pixel's half-open rectangle.
    next[1 * 4 + 1] = 0xff112233u;
    if (!AccumulateDirtyRow(bounds, previous + 4, next + 4, 4, 1)) return 3;
    if (bounds.left != 1 || bounds.right != 2 || bounds.top != 1 || bounds.bottom != 2) return 4;

    // Another changed pixel on the same row widens the rectangle horizontally.
    next[1 * 4 + 3] = 0xff445566u;
    if (!AccumulateDirtyRow(bounds, previous + 4, next + 4, 4, 1)) return 5;
    if (bounds.left != 1 || bounds.right != 4 || bounds.top != 1 || bounds.bottom != 2) return 6;

    // A later row widens the rectangle vertically and can extend left.
    next[2 * 4 + 0] = 0xff778899u;
    if (!AccumulateDirtyRow(bounds, previous + 8, next + 8, 4, 2)) return 7;
    if (bounds.left != 0 || bounds.right != 4 || bounds.top != 1 || bounds.bottom != 3) return 8;

    // An unchanged verification row keeps the existing bounds untouched.
    if (AccumulateDirtyRow(bounds, previous, next, 4, 0)) return 9;
    if (bounds.left != 0 || bounds.right != 4 || bounds.top != 1 || bounds.bottom != 3) return 10;

    std::printf("layered-surface-dirty: ok\n");
    return 0;
}
