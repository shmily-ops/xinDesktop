#include "apps/settings-shell/settings_tray.h"
#include "platform/windows/lume_resource.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <shellapi.h>

namespace lume::remake {
namespace {
NOTIFYICONDATAW TrayIcon(HWND owner) {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = owner;
    icon.uID = 1;
    return icon;
}
}

void SettingsTray::Attach(HWND owner) {
    auto icon = TrayIcon(owner);
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = Notify;
    icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_LUME_APP));
    lstrcpyW(icon.szTip, L"ice");
    available_ = Shell_NotifyIconW(NIM_ADD, &icon) || Shell_NotifyIconW(NIM_MODIFY, &icon);
    // The logon task can run before Explorer creates the notification area.
    if (available_) KillTimer(owner, Retry);
    else SetTimer(owner, Retry, 3000, nullptr);
}

void SettingsTray::Remove(HWND owner) {
    KillTimer(owner, Retry);
    auto icon = TrayIcon(owner);
    Shell_NotifyIconW(NIM_DELETE, &icon);
    available_ = false;
}

void SettingsTray::HandleEvent(HWND owner, LPARAM event, const wchar_t* open, const wchar_t* exit) const {
    if (event == WM_LBUTTONUP || event == NIN_SELECT || event == NIN_KEYSELECT) {
        PostMessageW(owner, Open, 0, 0);
        return;
    }
    if (event != WM_RBUTTONUP && event != WM_CONTEXTMENU) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, OpenCommand, open);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ExitCommand, exit);
    SetMenuDefaultItem(menu, OpenCommand, FALSE);
    POINT point{};
    GetCursorPos(&point);
    lume::platform::windows::ForegroundLease foreground;
    foreground.Record(owner);
    foreground.Activate();
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        point.x, point.y, 0, owner, nullptr);
    foreground.Release();
    DestroyMenu(menu);
    PostMessageW(owner, WM_NULL, 0, 0);
    if (command) PostMessageW(owner, WM_COMMAND, command, 0);
}
}
