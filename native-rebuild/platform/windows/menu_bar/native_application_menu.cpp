#include "platform/windows/menu_bar/native_application_menu.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <algorithm>
#include <map>
#include <utility>

namespace lume::platform::windows::menu_bar_native {
namespace {
std::wstring Label(const wchar_t* raw) {
    std::wstring value;
    for (std::size_t i = 0; raw[i]; ++i) {
        // Windows appends a mnemonic to CJK titles, e.g. 文件(&F). Omit the
        // suffix only on our strip, leaving the application's menu untouched.
        if (!value.empty() && (raw[i] == L'(' || raw[i] == L'（') && raw[i+1] == L'&' &&
            raw[i+2] != L'&' && raw[i+2] && (raw[i+3] == L')' || raw[i+3] == L'）') && !raw[i+4]) {
            while (!value.empty() && value.back() == L' ') value.pop_back();
            break;
        }
        if (raw[i] == L'&') { if (raw[i + 1] == L'&') ++i; else continue; }
        value.push_back(raw[i]);
    }
    return value;
}
bool Send(HWND target, UINT message, WPARAM w, LPARAM l, DWORD_PTR* output = nullptr) {
    DWORD_PTR result = 0;
    const bool ok = SendMessageTimeoutW(target, message, w, l,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 80, &result) != 0;
    if (output) *output = result;
    return ok;
}
struct Link { HMENU original = nullptr; unsigned position = 0; unsigned depth = 0; };
struct Command { HMENU original; unsigned position; UINT id; };
struct Session {
    HWND target;
    DWORD process;
    std::map<HMENU, Link> links;
    std::map<UINT, Command> commands;
    UINT next = 1000;
    bool Valid() const {
        DWORD current = 0;
        return IsWindow(target) && GetWindowThreadProcessId(target, &current) && current == process;
    }
    void Forget(HMENU menu) {
        const int count = GetMenuItemCount(menu);
        for (int i = count - 1; i >= 0; --i)
            if (const auto child = GetSubMenu(menu, i)) Forget(child);
        links.erase(menu);
    }
    void Clear(HMENU menu) {
        for (int i = GetMenuItemCount(menu) - 1; i >= 0; --i) {
            if (const auto child = GetSubMenu(menu, i)) {
                Forget(child);
                RemoveMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
                DestroyMenu(child);
            } else DeleteMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
        }
    }
    bool Populate(HMENU clone) {
        const auto found = links.find(clone);
        if (found == links.end() || !Valid()) return false;
        const auto link = found->second;
        if (link.depth > 8 || next > 3000) return false;
        if (!Send(target, WM_INITMENUPOPUP, reinterpret_cast<WPARAM>(link.original),
            MAKELPARAM(link.position, FALSE))) return false;
        Clear(clone);
        const int count = std::clamp(GetMenuItemCount(link.original), 0, 256);
        for (int i = 0; i < count && next < 3000; ++i) {
            wchar_t text[1024]{};
            MENUITEMINFOW original{sizeof(original)};
            original.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
            original.dwTypeData = text;
            original.cch = 1023;
            if (!GetMenuItemInfoW(link.original, static_cast<UINT>(i), TRUE, &original)) continue;
            MENUITEMINFOW item{sizeof(item)};
            item.fMask = MIIM_FTYPE | MIIM_STATE;
            item.fType = original.fType & (MFT_SEPARATOR | MFT_RADIOCHECK | MFT_MENUBREAK | MFT_MENUBARBREAK);
            item.fState = original.fState & (MFS_CHECKED | MFS_DISABLED | MFS_DEFAULT);
            if (!(item.fType & MFT_SEPARATOR)) {
                item.fMask |= MIIM_STRING;
                // Foreign owner-draw pointers and bitmap handles cannot be reused.
                // A captionless owner-draw entry remains explicitly unavailable.
                const wchar_t* title = *text ? text : L"…";
                item.dwTypeData = const_cast<wchar_t*>(title);
                if (!*text) item.fState |= MFS_DISABLED;
                if (original.hSubMenu && link.depth < 8) {
                    const auto child = CreatePopupMenu();
                    if (!child) return false;
                    AppendMenuW(child, MF_STRING | MF_DISABLED, 0, L"…");
                    links.emplace(child, Link{original.hSubMenu, static_cast<unsigned>(i), link.depth + 1});
                    item.fMask |= MIIM_SUBMENU;
                    item.hSubMenu = child;
                } else {
                    item.fMask |= MIIM_ID;
                    item.wID = next++;
                    commands.emplace(item.wID, Command{link.original, static_cast<unsigned>(i), original.wID});
                    if (original.hSubMenu) item.fState |= MFS_DISABLED;
                }
            }
            if (!InsertMenuItemW(clone, static_cast<UINT>(GetMenuItemCount(clone)), TRUE, &item)) {
                if (item.hSubMenu) { Forget(item.hSubMenu); DestroyMenu(item.hSubMenu); }
                return false;
            }
        }
        return true;
    }
};
thread_local Session* active = nullptr;
struct MenuHandle {
    HMENU value = nullptr;
    ~MenuHandle() { if (value) DestroyMenu(value); }
};
}
std::vector<Caption> Captions(HWND target) {
    std::vector<Caption> result;
    if (!IsWindow(target)) return result;
    const auto root = GetMenu(target);
    if (!root) return result;
    for (int i = 0, count = std::clamp(GetMenuItemCount(root), 0, 16); i < count; ++i) {
        wchar_t text[256]{};
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_STRING | MIIM_STATE | MIIM_SUBMENU | MIIM_FTYPE;
        item.dwTypeData = text;
        item.cch = 255;
        if (!GetMenuItemInfoW(root, static_cast<UINT>(i), TRUE, &item) || !*text ||
            (item.fType & MFT_SEPARATOR) || !item.hSubMenu) continue;
        result.push_back({Label(text), static_cast<unsigned>(i), !(item.fState & MFS_DISABLED)});
    }
    return result;
}
bool Track(HWND menuOwner, HWND target, unsigned position, POINT anchor, bool dispatch) {
    if (active || !IsWindow(menuOwner) || !IsWindow(target)) return false;
    const auto original = GetMenu(target);
    DWORD process = 0;
    GetWindowThreadProcessId(target, &process);
    if (!process || !original || !Send(target, WM_INITMENU, reinterpret_cast<WPARAM>(original), 0)) return false;
    const auto submenu = GetSubMenu(original, static_cast<int>(position));
    if (!submenu) return false;
    MenuHandle clone{CreatePopupMenu()};
    if (!clone.value || !AppendMenuW(clone.value, MF_STRING | MF_DISABLED, 0, L"…")) return false;
    Session session{target, process, {}, {}, 1000};
    session.links.emplace(clone.value, Link{submenu, position, 0});
    struct ActiveGuard { ~ActiveGuard() { active = nullptr; } } guard;
    active = &session;
    Send(target, WM_ENTERMENULOOP, TRUE, 0);
    lume::platform::windows::ForegroundLease foreground;
    foreground.Record(menuOwner);
    foreground.Activate();
    const auto command = TrackPopupMenuEx(clone.value, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN |
        TPM_RIGHTBUTTON, anchor.x, anchor.y, menuOwner, nullptr);
    const auto chosen = session.commands.find(command);
    const bool valid = session.Valid();
    Send(target, WM_MENUSELECT, MAKEWPARAM(0, 0xffff), 0);
    Send(target, WM_EXITMENULOOP, TRUE, 0);
    active = nullptr;
    foreground.Release();
    if (valid && (GetForegroundWindow() == menuOwner || !GetForegroundWindow()))
        ForegroundLease::TakeForeground(target);
    PostMessageW(menuOwner, WM_NULL, 0, 0);
    if (!dispatch || !valid || chosen == session.commands.end()) return true;
    const auto value = chosen->second;
    MENUITEMINFOW current{sizeof(current)};
    current.fMask = MIIM_ID | MIIM_STATE | MIIM_SUBMENU;
    if (!GetMenuItemInfoW(value.original, value.position, TRUE, &current) || current.hSubMenu ||
        current.wID != value.id || (current.fState & MFS_DISABLED)) return true;
    MENUINFO info{sizeof(info)};
    info.fMask = MIM_STYLE;
    if (GetMenuInfo(value.original, &info) && (info.dwStyle & MNS_NOTIFYBYPOS))
        PostMessageW(target, WM_MENUCOMMAND, value.position, reinterpret_cast<LPARAM>(value.original));
    else PostMessageW(target, WM_COMMAND, MAKEWPARAM(value.id, 0), 0);
    return true;
}
LRESULT Message(UINT message, WPARAM w, LPARAM l, bool& handled) {
    handled = false;
    auto* session = active;
    if (!session || !session->Valid()) return 0;
    const HMENU clone = reinterpret_cast<HMENU>(message == WM_INITMENUPOPUP || message == WM_UNINITMENUPOPUP ? w : l);
    const auto found = session->links.find(clone);
    if (found == session->links.end()) return 0;
    const auto link = found->second;
    if (message == WM_INITMENUPOPUP) {
        handled = true;
        if (!session->Populate(clone)) { session->Clear(clone); AppendMenuW(clone, MF_GRAYED, 0, L"…"); }
    } else if (message == WM_UNINITMENUPOPUP) {
        Send(session->target, message, reinterpret_cast<WPARAM>(link.original), MAKELPARAM(link.position, FALSE));
    } else if (message == WM_MENUSELECT) {
        auto id = LOWORD(w);
        if (!(HIWORD(w) & MF_POPUP)) {
            const auto item = session->commands.find(id);
            if (item != session->commands.end()) id = static_cast<WORD>(item->second.id);
        }
        Send(session->target, message, MAKEWPARAM(id, HIWORD(w)), reinterpret_cast<LPARAM>(link.original));
    } else if (message == WM_MENUCHAR) {
        DWORD_PTR result = 0;
        if (Send(session->target, message, w, reinterpret_cast<LPARAM>(link.original), &result)) {
            handled = true;
            return static_cast<LRESULT>(result);
        }
    }
    return 0;
}
}
