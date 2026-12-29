#pragma once

#include <windows.h>
#include <string>
#include <functional>

namespace lume::remake {
class SettingsCanvas;
bool ShowWhatsNew(HWND owner, const SettingsCanvas& host, const std::string& language,
    const std::wstring& version, const std::function<bool()>& saveMarker);
}
