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
    std::uint32_t streamline = 1;     // Legacy Shell-menu app mode; Dock app icons now use LumeGlassMenu.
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

// Colors mirror the approved preview palette. Caption and danger are the
// blended equivalents of the translucent CSS colors, because GDI drawing is
// opaque and cannot express an alpha channel.
struct MenuStylePalette {
    COLORREF background, foreground, disabled, hover, border, separator, caption, danger;
};

inline MenuStylePalette MenuStylePaletteFor(const MenuStyleOptions& options) {
    switch (static_cast<MenuStyleTheme>(options.theme)) {
    case MenuStyleTheme::Frosted:
        return {RGB(34, 36, 46), RGB(242, 242, 247), RGB(110, 112, 124),
                RGB(58, 60, 68), RGB(65, 67, 75), RGB(56, 58, 67), RGB(95, 97, 109),
                RGB(255, 107, 107)};
    case MenuStyleTheme::PureBlack:
        return {RGB(18, 19, 24), RGB(242, 242, 247), RGB(98, 100, 110),
                RGB(48, 50, 57), RGB(52, 54, 62), RGB(45, 47, 55), RGB(86, 87, 98),
                RGB(255, 107, 107)};
    case MenuStyleTheme::OfficialLight:
        return {RGB(235, 232, 244), RGB(35, 30, 43), RGB(139, 132, 149),
                RGB(220, 214, 233), RGB(221, 214, 233), RGB(207, 200, 219), RGB(139, 132, 149),
                RGB(196, 43, 28)};
    case MenuStyleTheme::Liquid:
    default:
        return {RGB(26, 28, 36), RGB(242, 242, 247), RGB(104, 106, 118),
                RGB(58, 60, 67), RGB(58, 60, 67), RGB(49, 51, 58), RGB(92, 93, 104),
                RGB(255, 107, 107)};
    }
}

inline bool MenuStyleIsDark(const MenuStyleOptions& options) {
    return static_cast<MenuStyleTheme>(options.theme) != MenuStyleTheme::OfficialLight;
}

// The blur slider maps to the box-blur radius used by ShellMenuAppearance's
// downsampled backdrop capture. 28 reproduces the original fixed radius of 4.
inline std::uint32_t MenuStyleBlurRadius(const MenuStyleOptions& options) {
    return std::min<std::uint32_t>(8, (options.blur + 3) / 7);
}

}
