#include "platform/windows/wallpaper/display.h"
#include "platform/windows/display_monitors.h"

namespace lume::platform::windows {

std::vector<MpvDisplay> EnumerateMpvDisplays() {
    std::vector<MpvDisplay> displays;
    for (const auto& monitor : ConnectedDisplayMonitors()) {
        displays.push_back({monitor.id, monitor.device, monitor.bounds, monitor.primary,
                            monitor.legacyId, !monitor.identity.empty()});
    }
    return displays;
}

}  // namespace lume::platform::windows
