#include "apps/settings-shell/ui/context_menu.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "platform/windows/menu_bar/start_menu.h"
#include <objbase.h>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <thread>

namespace {
using Role = LumeWidgetMenu::Role;
using Items = std::vector<LumeWidgetMenu::Entry>;
struct Footprint {
    HWND owner = nullptr;
    bool inspected = false, rounded = false, exactBounds = false, dark = false;
    bool fallback = false, materialAttached = false, transparentContent = false;
};
thread_local Footprint footprint;
bool NoMaterialLeases() {
    const auto module = GetModuleHandleW(L"LumeGlass.dll");
    if (!module) return true;
    const auto address = GetProcAddress(module, "LumeMaterialStatistics");
    LumeMaterialStatisticsFn statistics = nullptr;
    static_assert(sizeof(statistics) == sizeof(address));
    std::memcpy(&statistics, &address, sizeof(statistics));
    LumeMaterialStatisticsData result{sizeof(result)};
    return statistics && statistics(&result) && result.users == 0;
}
void CALLBACK InspectStatus(HWND owner, UINT, UINT_PTR timer, DWORD) {
    KillTimer(owner, timer);
    EnumThreadWindows(GetCurrentThreadId(), [](HWND menu, LPARAM) -> BOOL {
        wchar_t name[80]{};
        if (!IsWindowVisible(menu) || !GetClassNameW(menu, name, 80) ||
            wcscmp(name, L"Lume.Remake.ContextMenu.v1")) return TRUE;
        RECT client{}, bounds{};
        GetClientRect(menu, &client);
        const auto region = CreateRectRgn(0, 0, 0, 0);
        const int kind = GetWindowRgn(menu, region);
        GetRgnBox(region, &bounds);
        footprint.inspected = true;
        footprint.rounded = kind == COMPLEXREGION && !PtInRegion(region, 0, 0) &&
            PtInRegion(region, client.right / 2, 0);
        footprint.exactBounds = EqualRect(&client, &bounds) != FALSE;
        footprint.materialAttached = lume::remake::InspectContextMenuMaterial(menu).has_value();
        if (!footprint.exactBounds) std::cerr << "status region=" << bounds.left << ',' << bounds.top << ','
            << bounds.right << ',' << bounds.bottom << " client=" << client.left << ',' << client.top << ','
            << client.right << ',' << client.bottom << '\n';
        DeleteObject(region);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = client.right;
        info.bmiHeader.biHeight = -client.bottom;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        void* pixels = nullptr;
        const auto dc = CreateCompatibleDC(nullptr);
        const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (dc && bitmap && pixels) {
            const auto old = SelectObject(dc, bitmap);
            SendMessageW(menu, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
            const auto sample = static_cast<const UINT32*>(pixels)[
                static_cast<std::size_t>(client.bottom / 2) * client.right + 3];
            const unsigned alpha = sample >> 24;
            footprint.transparentContent = alpha <= 2 && (sample & 0x00ffffffu) == 0;
            footprint.dark = alpha > 0 && ((sample >> 16) & 255) * 255u < 150u * alpha &&
                ((sample >> 8) & 255) * 255u < 150u * alpha && (sample & 255) * 255u < 150u * alpha;
            SelectObject(dc, old);
        }
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        HIGHCONTRASTW contrast{sizeof(contrast)};
        footprint.fallback = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            (contrast.dwFlags & HCF_HIGHCONTRASTON);
        PostMessageW(footprint.owner, WM_KEYDOWN, VK_ESCAPE, 1);
        return FALSE;
    }, 0);
    if (!footprint.inspected) PostMessageW(owner, WM_KEYDOWN, VK_ESCAPE, 1);
}

bool ExerciseMenus(HWND owner) {
    lume::remake::SettingsCanvas host;
    if (!host.Initialize("en")) return false;
    const auto check = [&](const Items& items, bool application, std::initializer_list<WPARAM> keys,
                           UINT expected, const char* scenario,
                           lume::remake::ContextMenuAppearance appearance = lume::remake::ContextMenuAppearance::Settings) {
        for (const auto key : keys)
            if (!PostMessageW(owner, WM_KEYDOWN, key, 1)) return false;
        const auto command = lume::remake::TrackContextMenu(owner, {160, 160}, items, "en",
            &host, application, !application, appearance);
        if (command && *command == expected && !GetCapture() && NoMaterialLeases()) return true;
        std::cerr << "FAIL " << scenario << ", expected " << expected << ", got "
                  << (command ? std::to_string(*command) : "fallback") << '\n';
        return false;
    };

    // A checked child draws the current value with the settings host's detail format.
    const Items widget{{L"材质设置", 0, Role::Material, false, true,
        {{L"液态玻璃", 8, Role::Action, true}, {L"磨砂玻璃", 9}}}};
    if (!check(widget, false, {VK_HOME, VK_RIGHT, VK_DOWN, VK_RETURN}, 9, "shared canvas submenu") ||
        !check(widget, false, {VK_ESCAPE}, 0, "dismiss widget menu")) return false;

    const Items status{{L"Current input", 0, Role::Action, false, false},
        {L"Current keyboard", 11, Role::Action, true}, {L"", 0, Role::Separator},
        {L"Keyboard settings", 12, Role::Settings}};
    if (!check(status, true, {VK_HOME, VK_RETURN}, 11, "status checked selection",
            lume::remake::ContextMenuAppearance::DesktopStatus) ||
        !check(status, true, {VK_ESCAPE}, 0, "dismiss status menu",
            lume::remake::ContextMenuAppearance::DesktopStatus)) return false;
    const Items nested{{L"Unavailable", 91, Role::Action, false, false},
        {L"Input profiles", 0, Role::Action, false, true,
            {{L"Disabled child", 92, Role::Action, false, false},
             {L"Selected profile", 93, Role::Action, true},
             {L"Other profile", 94}}}};
    if (!check(nested, true, {VK_HOME, VK_RIGHT, VK_RETURN}, 93, "status nested disabled navigation",
            lume::remake::ContextMenuAppearance::DesktopStatus) ||
        !check(nested, true, {VK_HOME, VK_RIGHT, VK_ESCAPE, VK_ESCAPE}, 0, "status nested cancellation",
            lume::remake::ContextMenuAppearance::DesktopStatus)) return false;
    Items scrolling;
    for (UINT index = 0; index < 160; ++index)
        scrolling.push_back({L"Profile " + std::to_wstring(index), 200 + index});
    if (!check(scrolling, true, {VK_END, VK_RETURN}, 359, "status scroll to final item",
            lume::remake::ContextMenuAppearance::DesktopStatus)) return false;
    footprint = {}; footprint.owner = owner;
    if (!SetTimer(owner, 73, 230, InspectStatus)) return false;
    const auto inspected = lume::remake::TrackContextMenu(owner, {160, 160}, status, "en",
        &host, true, false, lume::remake::ContextMenuAppearance::DesktopStatus);
    KillTimer(owner, 73);
    if (!inspected || *inspected || !footprint.inspected || !footprint.rounded || !footprint.exactBounds ||
        (!footprint.fallback && !footprint.dark) ||
        (footprint.materialAttached && !footprint.transparentContent) || !NoMaterialLeases()) {
        std::cerr << "FAIL status rounded frosted footprint, inspected=" << footprint.inspected
            << " rounded=" << footprint.rounded << " exact=" << footprint.exactBounds
            << " dark=" << footprint.dark << " material=" << footprint.materialAttached
            << " transparentContent=" << footprint.transparentContent << '\n';
        return false;
    }
    std::cout << "Status footprint materialAttached=" << footprint.materialAttached
        << " transparentContent=" << footprint.transparentContent << '\n';

    ShowWindow(owner, SW_MINIMIZE);
    if (!IsIconic(owner) || !IsWindowVisible(owner)) return false;
    const Items tray{{L"Open", 1}, {L"", 0, Role::Separator}, {L"Quit", 2}};
    constexpr auto launchpad = lume::platform::windows::start_menu::Launchpad;
    const Items start{{L"Preferences", 1}, {L"", 0, Role::Separator}, {L"Launchpad", launchpad}, {L"Task Manager", 3},
        {L"", 0, Role::Separator}, {L"Restart", 6}, {L"Shut Down", 7},
        {L"", 0, Role::Separator}, {L"Quit Lumedesktop", 8}};
    const auto appearance = lume::remake::ContextMenuAppearance::StartMenu;
    return check(tray, true, {VK_END, VK_RETURN}, 2, "tray with minimized settings") &&
        check(start, true, {VK_HOME, VK_DOWN, VK_RETURN}, launchpad, "open launchpad via keyboard", appearance) &&
        check(start, true, {VK_HOME, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN}, 6, "skip start menu dividers", appearance) &&
        check(start, true, {VK_END, VK_UP, VK_ESCAPE}, 0, "cancel highlighted shutdown", appearance) &&
        check(start, true, {VK_END, VK_SPACE}, 8, "quit via keyboard", appearance) && IsIconic(owner);
}

constexpr UINT ClickOpeningMenu = WM_APP + 87;
LRESULT CALLBACK BarProc(HWND bar, UINT message, WPARAM wp, LPARAM lp) {
    if (message != ClickOpeningMenu) return DefWindowProcW(bar, message, wp, lp);
    const HWND menu = GetCapture();
    RECT bounds{};
    if (!menu || !GetClientRect(menu, &bounds) || bounds.right < 2 || bounds.bottom < 2) {
        PostMessageW(bar, WM_KEYDOWN, VK_ESCAPE, 1);
        return 0;
    }
    // Inspect the actual first presented content before dispatching a frame
    // timer. Its bottom row is above the final third row while opening.
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = bounds.right;
    info.bmiHeader.biHeight = -bounds.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    const auto dc = CreateCompatibleDC(nullptr);
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    const int x = bounds.right / 2;
    int height = 0;
    if (dc && bitmap && pixels) {
        const auto old = SelectObject(dc, bitmap);
        SendMessageW(menu, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
        GdiFlush();
        for (int y = 0; y < bounds.bottom; ++y)
            if (static_cast<const UINT32*>(pixels)[y * bounds.right + x] >> 24) height = y + 1;
        SelectObject(dc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    BOOL client = TRUE, animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &client, 0);
    SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &animate, 0);
    if (height && (client && animate ? height < bounds.bottom * .90f : height == bounds.bottom)) {
        const LPARAM point = MAKELPARAM(x, height * 85 / 100);
        SendMessageW(menu, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(menu, WM_LBUTTONUP, 0, point);
    }
    // Failing a hit test must not leave the modal loop waiting forever.
    PostMessageW(bar, WM_KEYDOWN, VK_ESCAPE, 1);
    return 0;
}

bool TopBar() {
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"Lume.Native.MenuBar";
    cls.lpfnWndProc = BarProc;
    if (!RegisterClassW(&cls)) return false;
    const auto owner = CreateWindowExW(WS_EX_TOOLWINDOW, cls.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
        40, 130, 480, 30, nullptr, nullptr, cls.hInstance, nullptr);
    if (!owner) return false;
    const Items rows{{L"First", 1}, {L"Second", 2}, {L"Third", 3}, {L"Last", 4}};
    if (!PostMessageW(owner, ClickOpeningMenu, 0, 0)) return false;
    const auto result = lume::remake::TrackContextMenu(owner, {160, 165}, rows, "en", nullptr, true,
        false, lume::remake::ContextMenuAppearance::DesktopStatus);
    DestroyWindow(owner);
    UnregisterClassW(cls.lpszClassName, cls.hInstance);
    if (result && *result == 4 && !GetCapture() && NoMaterialLeases()) return true;
    std::cerr << "FAIL opening top bar footprint, transformed click, or material cleanup\n";
    return false;
}

bool Run() {
    const HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Settings",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 480, 320, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!owner) return false;
    const bool passed = ExerciseMenus(owner) && TopBar();
    if (passed) std::cout << "PASS settings and compact widget-frosted status menus, selection, cancel, nested disabled rows, scroll, exact rounded footprint and released material leases\n";
    DestroyWindow(owner);
    return passed;
}
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto name = L"LumeRemakeContextMenu-" + std::to_wstring(GetCurrentProcessId());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return 77;
    int result = 1;
    std::thread fixture([&] {
        if (!SetThreadDesktop(desktop) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return;
        result = Run() ? 0 : 1;
        CoUninitialize();
    });
    fixture.join();
    if (!CloseDesktop(desktop)) return 1;
    return result;
}
