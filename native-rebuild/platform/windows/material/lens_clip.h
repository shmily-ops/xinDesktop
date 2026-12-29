#pragma once
#include <windows.h>
#include <cmath>
#include <vector>

namespace lume_glass {

inline RECT LensBody(float x, float y, float width, float height) noexcept {
  return {static_cast<LONG>(std::floor(x)), static_cast<LONG>(std::floor(y)),
          static_cast<LONG>(std::ceil(x + width)), static_cast<LONG>(std::ceil(y + height))};
}

// One local scene for all displays covered by the glass. The padded capture
// region alone must never add an adjacent display to the scene.
inline RECT CaptureRegion(const RECT& region, const std::vector<RECT>& monitors) noexcept {
  RECT result{};
  for (const auto& monitor : monitors) {
    RECT part{};
    if (IntersectRect(&part, &region, &monitor)) UnionRect(&result, &result, &part);
  }
  return result;
}

// Each lens draws once per display its body intersects. Neither another lens
// nor the texture's 64 px alignment can extend its shadow across a seam.
inline RECT LensScissor(const RECT& output, const RECT& monitor, int surfaceLeft, int surfaceTop,
                        float x, float y, float width, float height, int padding) noexcept {
  RECT body = LensBody(x, y, width, height);
  RECT visible{}, scissor{};
  if (!IntersectRect(&visible, &body, &monitor)) return {};
  InflateRect(&body, padding, padding);
  if (!IntersectRect(&visible, &body, &monitor) || !IntersectRect(&scissor, &visible, &output)) return {};
  OffsetRect(&scissor, -surfaceLeft, -surfaceTop);
  return scissor;
}

}  // namespace lume_glass
