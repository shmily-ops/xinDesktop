#pragma once

#include <windows.h>
#include <string_view>

namespace lume::remake {
class DesktopWidgetController;
class SettingsCanvas;
void ShowOrganizerIconEditor(HWND owner, POINT anchor, DesktopWidgetController& widgets,
    std::string_view language, const SettingsCanvas* host);
}
