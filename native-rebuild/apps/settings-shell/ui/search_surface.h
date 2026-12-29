#pragma once
#include <windows.h>

namespace lume::remake {

// The EDIT keeps focus, selection and IME. Only its pixels join the layered frame.
class SearchSurface final {
public:
    bool ShowCue(HWND edit) const;
    void Draw(HWND edit, HDC dc, UINT32* pixels, int width, int height, bool cueDrawn = false) const;
    void OnMessage(HWND edit, UINT message, WPARAM wParam, bool layered = true);
    bool Composing() const { return composing_; }

private:
    bool composing_ = false;
    bool caretVisible_ = false;
    UINT_PTR timer_ = 0;
};

}  // namespace lume::remake
