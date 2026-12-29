#pragma once

#include <windows.h>
#include <shobjidl.h>
#include <memory>
#include <string>
#include <vector>

namespace lume::platform::windows {

inline constexpr UINT ShellMenuAddToDock = 0x8100;
inline constexpr UINT ShellMenuAddToLaunchpad = 0x8101;

struct ShellMenuContentAction {
    UINT command = 0;
    std::wstring label;
    bool enabled = true;
};

struct ShellMenuContentOptions {
    UINT shellCommandFirst = 1;
    UINT shellCommandLast = 0x7fff;
    UINT showAllCommand = 0;
    UINT renameCommand = 0;
    std::wstring showAllLabel = L"Show All Options";
    std::wstring moreActionsLabel = L"More Actions";
    std::wstring copyPathLabel;
    std::wstring createShortcutLabel;
    std::vector<ShellMenuContentAction> appActions;
};

// Groups a borrowed Shell menu without changing its items or submenu handles.
// Destroy this object before destroying the original menu. The original stays
// available for the full-menu action and as the fallback if grouping fails.
class ShellMenuContent final {
public:
    ShellMenuContent(HMENU original, IContextMenu* context, const ShellMenuContentOptions& options);
    ~ShellMenuContent();
    ShellMenuContent(const ShellMenuContent&) = delete;
    ShellMenuContent& operator=(const ShellMenuContent&) = delete;

    HMENU Menu() const;
    bool Grouped() const;
    // Synthetic menus have no extension initialization. Borrowed dynamic
    // submenus keep their original handle for IContextMenu2/IContextMenu3.
    HMENU NativePopup(HMENU displayed) const;

private:
    struct State;
    HMENU original_ = nullptr;
    std::unique_ptr<State> state_;
};

}
