#pragma once
#include "core/desktop_icons/desktop_icons_policy.h"

namespace lume::remake {
constexpr desktop_icons::Preferences DefaultDesktopIconsPreferences(bool manuallyHidden = false) {
    desktop_icons::Preferences defaults;
    defaults.enabled = true;
    defaults.fullyHidden = false;
    defaults.enableAutoHide = true;
    defaults.autoHideDelay = 5;
    defaults.showIconsOnAnyInput = true;
    // A previous double-click is user state, independent of idle hiding.
    defaults.manuallyHidden = manuallyHidden;
    return defaults;
}
} // namespace lume::remake
