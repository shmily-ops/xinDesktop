#pragma once

#include "core/dock/dock_model.h"
#include <windows.h>
#include <algorithm>
#include <optional>

namespace lume::platform::windows {
struct DockMenuAnchor {
    HWND owner;
    RECT bounds;
    dock::Edge edge;
};

inline thread_local std::optional<DockMenuAnchor> activeDockMenuAnchor;

class DockMenuAnchorScope {
public:
    DockMenuAnchorScope(HWND owner, RECT bounds, dock::Edge edge) : previous_(activeDockMenuAnchor) {
        activeDockMenuAnchor = DockMenuAnchor{owner, bounds, edge};
    }
    ~DockMenuAnchorScope() { activeDockMenuAnchor = previous_; }
    DockMenuAnchorScope(const DockMenuAnchorScope&) = delete;
    DockMenuAnchorScope& operator=(const DockMenuAnchorScope&) = delete;
private:
    std::optional<DockMenuAnchor> previous_;
};

inline std::optional<DockMenuAnchor> DockMenuAnchorFor(HWND owner) {
    if (!activeDockMenuAnchor || activeDockMenuAnchor->owner != owner ||
        IsRectEmpty(&activeDockMenuAnchor->bounds)) return {};
    return activeDockMenuAnchor;
}

struct DockMenuPlacement {
    RECT bounds;
    bool pointsToStart;
    LONG tip;
    bool horizontalEdge;
};

inline DockMenuPlacement PlaceDockMenu(const DockMenuAnchor& anchor, POINT point, RECT work,
                                       LONG width, LONG height, LONG overlap, LONG tipInset) {
    const bool vertical = dock::Vertical(anchor.edge);
    const bool pointsToStart = anchor.edge == dock::Edge::Left || anchor.edge == dock::Edge::Top;
    LONG preferredX = point.x - width / 2;
    LONG preferredY = point.y - height / 2;
    if (vertical)
        preferredX = pointsToStart ? anchor.bounds.right - overlap : anchor.bounds.left + overlap - width;
    else
        preferredY = pointsToStart ? anchor.bounds.bottom - overlap : anchor.bounds.top + overlap - height;
    const LONG left = std::clamp(preferredX, work.left, work.right - width);
    const LONG top = std::clamp(preferredY, work.top, work.bottom - height);
    const LONG span = vertical ? height : width;
    const LONG inset = std::min(tipInset, span / 2);
    const LONG tip = std::clamp(vertical ? point.y - top : point.x - left, inset, span - inset);
    return {{left, top, left + width, top + height}, pointsToStart, tip, !vertical};
}
}
