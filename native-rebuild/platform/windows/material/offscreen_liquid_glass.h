#pragma once
#include "material_api.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace lume::platform::windows::material {
struct Rect { float left = 0, top = 0, right = 0, bottom = 0; };
// Local surface including shadow. Rect is in pane DIPs. Pixels are premultiplied BGRA.
struct Frame {
    unsigned width = 0, height = 0;
    Rect rect;
    std::vector<std::uint32_t> pixels;
};
// Explicit background, production shaders. No HWND, capture, timer or render thread.
// Call on one thread. Reset when the preview is no longer visible.
class OffscreenLiquidGlass final {
public:
    enum class Driver { Hardware, Warp };
    explicit OffscreenLiquidGlass(Driver driver = Driver::Hardware);
    ~OffscreenLiquidGlass();
    OffscreenLiquidGlass(const OffscreenLiquidGlass&) = delete;
    OffscreenLiquidGlass& operator=(const OffscreenLiquidGlass&) = delete;
    // Source is borrowed for this call. Centred cover crop. Negative radius selects a capsule.
    // On failure ignore output and paint the fallback.
    bool Render(const std::uint32_t* source, unsigned sourceWidth, unsigned sourceHeight,
        float paneWidthDip, float paneHeightDip, Rect lensDip, float dpiScale,
        const LumeStudioSettings& settings, Frame& output, float cornerRadiusDip = -1.f);
    void Reset();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Driver driver_;
};
}  // namespace lume::platform::windows::material
