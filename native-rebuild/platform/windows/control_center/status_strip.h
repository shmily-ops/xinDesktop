#pragma once
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include <functional>
#include <memory>

namespace lume::platform::windows::control_center {
// One non-activating strip on each selected desktop. The Dock owns the single
// control panel so moving between these buttons cannot stack multiple panels.
class StatusStrip final {
public:
    enum class Icon { Tray, Focus, Wifi, Bluetooth, Sound, Battery, Input, Search, Center, Clock, Display };
    using Activate = std::function<void(Icon, RECT, bool)>;
    enum class MenuKind { Standard, Start };
    using Menu = std::optional<UINT>(*)(HWND, POINT, const std::vector<LumeWidgetMenu::Entry>&, MenuKind);
    static void SetMenu(Menu menu);
    static std::optional<UINT> PresentMenu(HWND, POINT, const std::vector<LumeWidgetMenu::Entry>&, MenuKind);
    static void SetTopBarRegions(const void* owner, const std::vector<RECT>& regions);
    static void InputMenu(HWND owner, RECT anchor, HWND target = nullptr);
    static void ClockMenu(HWND owner, RECT anchor);
    StatusStrip();
    ~StatusStrip();
    StatusStrip(const StatusStrip&) = delete;
    StatusStrip& operator=(const StatusStrip&) = delete;
    bool Show(HINSTANCE instance, RECT work, Activate activate);
    void Refresh();
private:
    struct Strip;
    std::shared_ptr<Strip> strip_;
};
}
