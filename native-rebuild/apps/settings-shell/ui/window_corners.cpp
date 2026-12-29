#include "apps/settings-shell/ui/window_corners.h"
#include <algorithm>
#include <cmath>

namespace lume::remake {
namespace {
// The window has a solid background. Premultiply its colour by the fractional
// area of the pixel inside the curve, so any desktop can show through.
UINT32 Mask(UINT32 color, UINT32 alpha) {
    if (!alpha) return 0;
    const auto channel = [alpha](UINT32 c) { return ((c & 255u) * alpha + 127u) / 255u; };
    return (alpha << 24) | (channel(color >> 16) << 16) | (channel(color >> 8) << 8) | channel(color);
}
}

void WindowCorners::Build(int extent) {
    // Integrate the exact horizontal coverage of a superellipse across each
    // pixel. Its curvature approaches zero where it meets the straight edges.
    constexpr double exponent = 2.4;
    constexpr int samples = 32;
    for (int y = 0; y < extent; ++y) {
        std::array<double, MaxExtent> row{};
        for (int k = 0; k < samples; ++k) {
            const double v = 1.0 - (y + (k + .5) / samples) / extent;
            const double inset = extent * (1.0 - std::pow(1.0 - std::pow(v, exponent), 1.0 / exponent));
            for (int x = 0; x <= y; ++x) row[x] += std::clamp(x + 1.0 - inset, 0.0, 1.0);
        }
        for (int x = 0; x <= y; ++x) {
            const BYTE alpha = static_cast<BYTE>(std::lround(row[x] * 255 / samples));
            coverage_[y * extent + x] = coverage_[x * extent + y] = alpha;
        }
    }
    extent_ = extent;
}

void WindowCorners::Apply(UINT32* pixels, int width, int height, UINT dpi) {
    const int extent = std::min({MulDiv(22, static_cast<int>(dpi), 96), MaxExtent, width / 2, height / 2});
    if (!pixels || extent <= 0) return;
    if (extent_ != extent) Build(extent);
    for (int y = 0; y < extent; ++y) {
        auto* top = pixels + static_cast<size_t>(y) * width;
        auto* bottom = pixels + static_cast<size_t>(height - 1 - y) * width;
        for (int x = 0; x < extent; ++x) {
            const BYTE alpha = coverage_[y * extent + x];
            if (alpha == 255) break;
            const int right = width - 1 - x;
            top[x] = Mask(top[x], alpha);
            top[right] = Mask(top[right], alpha);
            bottom[x] = Mask(bottom[x], alpha);
            bottom[right] = Mask(bottom[right], alpha);
        }
    }
}
} // namespace lume::remake
