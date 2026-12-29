#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>

namespace lume::platform::windows {

// User-tunable appearance of the Shell #32768 context menu. The same POD is
// sent to LumeIconHost.exe through organizer_icon_ipc::Message, so keep it a
// flat list of integers and never put pointers or STL types in it.
enum class MenuStyleTheme : std::uint32_t {
    Liquid = 0,       // Dark liquid glass (the dock / island palette).
    Frosted = 1,      // Darker, more opaque frosted glass.
    PureBlack = 2,    // Near-black translucent.
    OfficialLight = 3,// Official frosted lavender-grey.
    Last = OfficialLight
};

struct MenuStyleOptions {
    std::uint32_t theme = 0;
    std::uint32_t corner = 14;        // DIPs, 0..28.
    std::uint32_t blur = 28;          // Backdrop blur, 0..60.
    std::uint32_t opacity = 72;       // Glass tint strength, 30..100.
    std::uint32_t endTaskAccent = 0;  // Draw "End task" in warning red.
    std::uint32_t streamline = 1;     // Running apps get the flat 4-item menu.
};

inline constexpr MenuStyleOptions DefaultMenuStyle{0, 14, 28, 72, 0, 1};

inline MenuStyleOptions SanitizeMenuStyle(MenuStyleOptions value) {
    value.theme = std::min<std::uint32_t>(value.theme, static_cast<std::uint32_t>(MenuStyleTheme::Last));
    value.corner = std::clamp<std::uint32_t>(value.corner, 0, 28);
    value.blur = std::clamp<std::uint32_t>(value.blur, 0, 60);
    value.opacity = std::clamp<std::uint32_t>(value.opacity, 30, 100);
    value.endTaskAccent = value.endTaskAccent ? 1u : 0u;
    value.streamline = value.streamline ? 1u : 0u;
    return value;
}

struct MenuStylePalette {
    COLORREF background, foreground, disabled, hover, border, separator;
};

inline MenuStylePalette MenuStylePaletteFor(const MenuStyleOptions& options) {
    switch (static_cast<MenuStyleTheme>(options.theme)) {
    case MenuStyleTheme::Frosted:
        return {RGB(40, 44, 58), RGB(240, 242, 250), RGB(150, 155, 175),
                RGB(76, 82, 102), RGB(92, 98, 116), RGB(96, 102, 120)};
    case MenuStyleTheme::PureBlack:
        return {RGB(18, 19, 24), RGB(245, 245, 250), RGB(140, 142, 155),
                RGB(52, 54, 64), RGB(56, 58, 70), RGB(62, 64, 78)};
    case MenuStyleTheme::OfficialLight:
        return {RGB(235, 232, 244), RGB(35, 30, 43), RGB(130, 126, 142),
                RGB(220, 214, 233), RGB(210, 204, 224), RGB(206, 200, 218)};
    case MenuStyleTheme::Liquid:
    default:
        return {RGB(26, 28, 36), RGB(242, 242, 247), RGB(160, 160, 178),
                RGB(62, 64, 76), RGB(64, 66, 78), RGB(72, 74, 88)};
    }
}

// The blur slider maps to the box-blur radius used by ShellMenuAppearance's
// downsampled backdrop capture. 28 reproduces the original fixed radius of 4.
inline std::uint32_t MenuStyleBlurRadius(const MenuStyleOptions& options) {
    return std::min<std::uint32_t>(8, (options.blur + 3) / 7);
}

}
