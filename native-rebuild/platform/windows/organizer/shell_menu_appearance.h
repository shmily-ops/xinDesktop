#pragma once

#include "platform/windows/organizer/menu_style.h"
#include <windows.h>
#include <memory>
#include <string>

namespace lume::platform::windows {

// Applies the file-menu appearance to items with public text in the original
// HMENU. Windows owns navigation, scrolling, capture and command selection.
// Extensions without readable text retain their own drawing.
class ShellMenuAppearance final {
public:
    // accentCommand is the menu item id of "End task" when the user opted into
    // the red warning accent; 0 disables it. The host owns the command base.
    ShellMenuAppearance(HWND owner, POINT point, MenuStyleOptions style = DefaultMenuStyle,
                        UINT accentCommand = 0, std::wstring title = {});
    ~ShellMenuAppearance();
    ShellMenuAppearance(const ShellMenuAppearance&) = delete;
    ShellMenuAppearance& operator=(const ShellMenuAppearance&) = delete;

    // Extensions see their original data while they populate a submenu.
    void BeforeInitialize(HMENU popup);
    void AfterInitialize(HMENU popup);
    bool HandleMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result);
    void Restore();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
