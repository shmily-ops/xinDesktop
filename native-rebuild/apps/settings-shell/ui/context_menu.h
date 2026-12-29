#pragma once

#include "platform/windows/material/material_api.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include <string_view>

namespace lume::remake {
class SettingsCanvas;
enum class ContextMenuAppearance { Settings, DesktopStatus, StartMenu };
// DesktopStatus shares the existing Dock/widget frosted material and presents
// its compact content in the same lease. System fallback stays readable.

// Screen coordinates use physical pixels. A null result preserves the native
// fallback, while zero means that the user dismissed the menu.
std::optional<UINT> TrackContextMenu(HWND owner, POINT position,
    const std::vector<LumeWidgetMenu::Entry>& entries, std::string_view language,
    const SettingsCanvas* host = nullptr, bool applicationScope = false,
    bool translateWidgetRoles = true,
    ContextMenuAppearance appearance = ContextMenuAppearance::Settings);
void CancelContextMenus();
// Read-only diagnostics on the menu's UI thread. Empty means no active lease.
std::optional<LumeMaterialStatus> InspectContextMenuMaterial(HWND window);
}
