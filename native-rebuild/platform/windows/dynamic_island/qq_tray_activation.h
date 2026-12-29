#pragma once
#include <windows.h>
#include <shellapi.h>
#include <cwchar>

namespace lume::platform::windows::qq_tray {
// Electron's Windows NotifyIconHost uses WM_APP + 1 and assigns IDs from
// kBaseIconId (2) + 1. This is a compatibility path, not a general Shell API.
// Require the actual icon on the QQ frame's own UI thread. Never send input
// to a guessed screen position or show any of Chromium's hidden child HWNDs.
using IconRect = HRESULT (WINAPI *)(const NOTIFYICONIDENTIFIER*, RECT*);
inline bool RequestOpen(HWND frame, DWORD pid, IconRect getRect = Shell_NotifyIconGetRect) {
    DWORD owner = 0;
    const auto thread = GetWindowThreadProcessId(frame, &owner);
    if (!thread || !pid || owner != pid || !getRect) return false;
    struct Host {
        HWND window = nullptr;
        static BOOL CALLBACK Find(HWND window, LPARAM data) {
            wchar_t name[64]{};
            if (!GetClassNameW(window, name, 64) || std::wcscmp(name, L"Electron_NotifyIconHostWindow"))
                return TRUE;
            auto& match = *reinterpret_cast<Host*>(data);
            if (match.window) { match.window = nullptr; return FALSE; }
            match.window = window;
            return TRUE;
        }
    } host;
    if (!EnumThreadWindows(thread, Host::Find, reinterpret_cast<LPARAM>(&host)) || !host.window) return false;
    NOTIFYICONIDENTIFIER icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = host.window;
    icon.uID = 3;
    RECT bounds{};
    if (getRect(&icon, &bounds) != S_OK || IsRectEmpty(&bounds) ||
        GetWindowThreadProcessId(host.window, &owner) != thread || owner != pid ||
        GetWindowThreadProcessId(frame, &owner) != thread || owner != pid) return false;
    AllowSetForegroundWindow(pid);
    DWORD_PTR handled = 0;
    return SendMessageTimeoutW(host.window, WM_APP + 1, icon.uID, WM_LBUTTONDOWN,
        SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 200, &handled) && handled;
}
}
