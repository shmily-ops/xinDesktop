#pragma once

#include "apps/shell/dock_session.h"
#include <string_view>

namespace lume::remake {
class DockController;
class MaterialSettings;
class SettingsCanvas;

void ShowDockQuickEditor(HWND owner, POINT anchor, shell::DockSettingsSection section,
                         DockController& dock, MaterialSettings& materials,
                         std::string_view language, const SettingsCanvas* host);
}
