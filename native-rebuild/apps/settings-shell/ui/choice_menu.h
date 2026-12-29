#pragma once

#include <windows.h>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace lume::remake {

// The anchor is in screen pixels. The menu owns its resources for this call and
// returns a zero-based option only after explicit selection, or -1 on dismissal.
int TrackChoiceMenu(HWND owner, const RECT& anchorScreen,
    const std::vector<std::wstring>& options, int selected, std::string_view language);

// Toggle choices independently without closing the menu. Commit returns false
// to keep the previous selection when the backing store rejects a change.
void TrackMultiChoiceMenu(HWND owner, const RECT& anchorScreen, const std::vector<std::wstring>& options,
    int mask, std::string_view language, std::wstring title, std::wstring hint, std::function<bool(int)> commit);

} // namespace lume::remake
