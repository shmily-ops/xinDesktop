#pragma once

#include <windows.h>
#include <array>

namespace lume::remake {

class WindowCorners final {
public:
    void Apply(UINT32* pixels, int width, int height, UINT dpi);

private:
    void Build(int extent);
    static constexpr int MaxExtent = 128;
    std::array<BYTE, MaxExtent * MaxExtent> coverage_{};
    int extent_ = 0;
};

} // namespace lume::remake
