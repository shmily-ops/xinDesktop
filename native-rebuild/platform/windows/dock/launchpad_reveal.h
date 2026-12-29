#pragma once

#include "platform/windows/widget_ui/widget_canvas.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lume::platform::windows {

// The glass and the layered window use the same transform, including on a
// reversal. Only the contents move; the monitor and its backdrop stay put.
struct LaunchpadReveal {
    float scale, x, y;
    static LaunchpadReveal At(float progress, float width, float height) {
        const float t = std::clamp(progress, 0.f, 1.f);
        const float distance = (1 - t) * (1 - .4f * t);
        const float inset = .029f * distance;
        return {1 - 2 * inset, width * inset, height * inset + std::min(16.f, height * .025f) * distance};
    }
};

// A cold glass surface can arrive after most of the opening. Keep the original
// grid in the existing bitmap and sample only the occupied strips into the
// existing window DIB. The many empty areas need just a solid dimming colour.
class LaunchpadRevealRaster {
    struct Strip { int left, top, right, bottom; };
    std::vector<Strip> strips;
    // Expand premultiplied BGRA into four 16-bit lanes for one linear blend.
    static std::uint32_t Mix(std::uint32_t a, std::uint32_t b, unsigned weight) {
        constexpr std::uint64_t mask = 0x00ff00ff00ff00ffull;
        const auto expand = [mask](std::uint64_t v) { return (v | (v << 24)) & mask; };
        const auto pair = ((expand(a) * (256 - weight) + expand(b) * weight + 0x0080008000800080ull) >> 8) & mask;
        return static_cast<std::uint32_t>(pair | (pair >> 24));
    }
public:
    void Reset() { strips.clear(); }
    void Release() { std::vector<Strip>().swap(strips); }
    void Draw(const WidgetBitmap& src, std::uint32_t* out, LaunchpadReveal pose, unsigned shade) {
        const int w = static_cast<int>(src.width), h = static_cast<int>(src.height);
        if (strips.empty()) {
            // One-pixel gutters include both taps of the bilinear filter.
            for (int y = 0; y < h; y += 8) {
                const int bottom = std::min(y + 8, h);
                int left = -1;
                for (int x = 0; x < w; x += 32) {
                    const int right = std::min(x + 32, w);
                    bool occupied = false;
                    for (int row = y; row < bottom && !occupied; ++row) {
                        const auto* line = src.pixels.data() + row * w;
                        occupied = std::any_of(line + x, line + right, [](auto p) { return p > 0x01000000u; });
                    }
                    if (occupied && left < 0) left = x;
                    if (left >= 0 && (!occupied || right == w)) {
                        strips.push_back({left - 1, y - 1, (occupied ? right : x) + 1, bottom + 1});
                        left = -1;
                    }
                }
            }
        }
        // The source includes a 1/255 hit-test fill. Keep the empty pixels
        // identical inside and outside the sampled strips.
        std::fill_n(out, src.pixels.size(), (1 + shade * 254 / 255) << 24);
        const float inverse = 1 / pose.scale;
        const auto step = static_cast<int>(std::lround(inverse * 65536));
        for (const auto& strip : strips) {
            const int top = std::max(0, static_cast<int>(strip.top * pose.scale + pose.y));
            const int bottom = std::min(h, static_cast<int>(std::ceil(strip.bottom * pose.scale + pose.y)));
            const int left = std::max(0, static_cast<int>(strip.left * pose.scale + pose.x));
            const int right = std::min(w, static_cast<int>(std::ceil(strip.right * pose.scale + pose.x)));
            const auto start = static_cast<std::int64_t>(((left + .5f - pose.x) * inverse - .5f) * 65536);
            for (int y = top; y < bottom; ++y) {
                const float sy = std::clamp((y + .5f - pose.y) * inverse - .5f, 0.f, float(h - 1));
                const int row = static_cast<int>(sy);
                const unsigned wy = static_cast<unsigned>((sy - row) * 256);
                const auto* upper = src.pixels.data() + row * w;
                const auto* lower = src.pixels.data() + std::min(row + 1, h - 1) * w;
                auto pos = start;
                for (int x = left; x < right; ++x, pos += step) {
                    const auto sx = std::clamp<std::int64_t>(pos, 0, std::int64_t(w - 1) << 16);
                    const int i = static_cast<int>(sx >> 16), j = std::min(i + 1, w - 1);
                    const unsigned wx = (sx >> 8) & 255;
                    const auto pixel = Mix(Mix(upper[i], upper[j], wx), Mix(lower[i], lower[j], wx), wy);
                    out[y * w + x] = pixel + ((shade * (255 - (pixel >> 24)) / 255) << 24);
                }
            }
        }
    }
};
}  // namespace lume::platform::windows
