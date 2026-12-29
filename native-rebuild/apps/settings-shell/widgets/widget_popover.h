#pragma once
#include <string_view>

namespace lume::remake {
// The native widget windows live on the settings host's UI thread.
class SettingsCanvas;
void InstallWidgetPopover(std::string_view language, const SettingsCanvas* host = nullptr);
void UninstallWidgetPopover();
}
