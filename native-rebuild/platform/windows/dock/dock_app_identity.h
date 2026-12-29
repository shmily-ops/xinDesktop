#pragma once
#include <windows.h>
#include <map>
#include <string>

struct IShellLinkW;

namespace lume::platform::windows::dock_identity {
// Identity keys only (lowercase AUMID or opaque profile: key), never launch strings. An
// empty key means the caller must keep the original path/shortcut semantics.
// Share processIds within one enumeration only: separate windows of the same
// process can have different explicit IDs, and PIDs are eventually reused.
std::string WindowAppId(HWND window, DWORD pid, std::map<DWORD, std::string>* processIds = nullptr);
std::string ShortcutAppId(IShellLinkW* loaded);
std::string ShortcutAppId(const std::string& path);
bool SharedHost(const std::wstring& exe);
bool RequiresShortcut(IShellLinkW* loaded, const wchar_t* target);
} // namespace lume::platform::windows::dock_identity
