#pragma once
#include "core/clock/clock_types.h"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace lume::platform::windows {
struct ClockBitmap {
    unsigned width = 0;
    unsigned height = 0;
    int originX = 0;
    int originY = 0;
    // With a material the whole bitmap is the widget's rounded body.
    bool panel = false;
    float cornerRadius = 0;  // DIP
    std::vector<std::uint32_t> pixels;
};
// Uses any adjacent private fonts and falls back to Windows system fonts when absent.
// Pixels are top-down premultiplied BGRA, suitable for UpdateLayeredWindow.
class ClockRenderer final {
public:
    ClockRenderer();
    ~ClockRenderer();
    bool Initialize();
    // Whose corner radius a panel takes (glass_scope.h); 12 is the time widget's own.
    void SetGlassScope(std::uint32_t scope) { glassScope_ = scope; }
    void SetWeather(clock::Weather value) { weather_ = std::move(value); }
    bool Render(clock::Style style, const clock::Appearance& appearance,
                const SYSTEMTIME& time, unsigned dpi, ClockBitmap& bitmap, bool interactive = false);
    bool Animating()const{return animating_;}
private:
    struct State;
    std::unique_ptr<State> state_;
    std::uint32_t glassScope_ = 12;
    bool animating_=false;
    clock::Weather weather_;
};
} // namespace lume::platform::windows
