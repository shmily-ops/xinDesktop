#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lume::platform::windows {

// Lume's own context-menu surface: Direct2D content over the same shared
// IceGlass material as the Dock. It deliberately does not wrap a Win32
// HMENU, so item spacing, icons, hover pills and corners can follow the
// desktop design instead of the system menu metric.
class IceGlassMenu final {
public:
    enum class Icon {
        None, Open, NewWindow, Pin, Unpin, Reveal, More, Minimize, Close,
        EndTask, Copy, Shield, Properties
    };

    struct Item {
        std::wstring label;
        int command = 0;
        std::uint64_t window = 0;
        Icon icon = Icon::None;
        bool enabled = true;
        bool danger = false;
        bool checked = false;
        bool separator = false;
        std::vector<Item> children;
    };

    struct Options {
        std::wstring title;
        std::wstring subtitle;
        std::shared_ptr<const WidgetBitmap> icon;
        bool frosted = false;
        bool solid = false;
        bool acrylic = false;
        bool reducedMotion = false;
        float cornerRadius = 14.f;
    };

    struct Result {
        int command = 0;
        std::uint64_t window = 0;
    };

    // Blocks in a modal popup loop until an item is chosen, Escape is pressed
    // or the popup loses capture/activation. `point` is the screen anchor.
    static Result Show(HWND owner, POINT point, const Options& options, std::vector<Item> items);
};

}  // namespace lume::platform::windows
