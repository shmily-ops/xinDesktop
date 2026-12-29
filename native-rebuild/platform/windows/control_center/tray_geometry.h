#pragma once
#include "platform/windows/control_center/system_controls.h"
#include <algorithm>

namespace lume::platform::windows::control_center {
// Work in physical screen coordinates, including monitors left/above primary.
// Explorer owns the size. Recompute from its actual bounds after a DPI change.
inline POINT TrayOrigin(POINT anchor, TrayPlacement placement, RECT work, LONG width, LONG height) {
    const LONG left = placement == TrayPlacement::Left ? anchor.x - width :
        placement == TrayPlacement::Right ? anchor.x : anchor.x - width / 2;
    const LONG top = placement == TrayPlacement::Above ? anchor.y - height :
        placement == TrayPlacement::Below ? anchor.y : anchor.y - height / 2;
    return {std::clamp(left, work.left, std::max(work.left, work.right - width)),
            std::clamp(top, work.top, std::max(work.top, work.bottom - height))};
}
}
