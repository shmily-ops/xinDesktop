#include "apps/settings-shell/ui/search_surface.h"
#include <commctrl.h>
#include <cstddef>

namespace lume::remake {

bool SearchSurface::ShowCue(HWND edit) const {
    return edit && !composing_ && IsWindowVisible(edit) && GetWindowTextLengthW(edit) == 0;
}

void SearchSurface::Draw(HWND edit, HDC dc, UINT32* pixels, int width, int height, bool cueDrawn) const {
    if (cueDrawn && (!caretVisible_ || GetFocus() != edit)) return;
    RECT area{};
    if (!edit || !dc || !pixels || !(GetWindowLongPtrW(edit, GWL_STYLE) & WS_VISIBLE) ||
        !GetClientRect(edit, &area)) return;
    MapWindowPoints(edit, GetParent(edit), reinterpret_cast<POINT*>(&area), 2);
    const RECT frame{0, 0, width, height};
    RECT clip{};
    if (!IntersectRect(&clip, &area, &frame)) return;

    const int state = SaveDC(dc);
    if (!state) return;
    IntersectClipRect(dc, clip.left, clip.top, clip.right, clip.bottom);
    SetViewportOrgEx(dc, area.left, area.top, nullptr);
    // An empty field already has its DirectWrite hint. Composite only the caret.
    if (!cueDrawn)
        SendMessageW(edit, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_ERASEBKGND);
    // The system caret is not part of WM_PRINTCLIENT. Its native rectangle
    // already follows the edit's horizontal scroll, font and current DPI.
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (caretVisible_ && GetFocus() == edit && GetGUIThreadInfo(GetCurrentThreadId(), &info) &&
        info.hwndCaret == edit) {
        InvertRect(dc, &info.rcCaret);
    }
    RestoreDC(dc, state);
    GdiFlush();

    // GDI leaves alpha undefined. Only this solid search field is opaque.
    for (LONG y = clip.top; y < clip.bottom; ++y) {
        auto* row = pixels + static_cast<std::size_t>(y) * width;
        for (LONG x = clip.left; x < clip.right; ++x) row[x] |= 0xff000000u;
    }
}

void SearchSurface::OnMessage(HWND edit, UINT message, WPARAM wParam, bool layered) {
    switch (message) {
    case WM_TIMER:
        if (!timer_ || wParam != timer_) return;
        break;
    case WM_IME_STARTCOMPOSITION:
        composing_ = true;
        break;
    case WM_IME_ENDCOMPOSITION: case WM_KILLFOCUS: case WM_DESTROY:
        composing_ = false;
        break;
    case WM_MOUSEMOVE:
        if (!(wParam & MK_LBUTTON)) return;
        break;
    case WM_SETFOCUS: case WM_SHOWWINDOW: case WM_SETTINGCHANGE:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_KEYDOWN: case WM_CHAR: case WM_IME_COMPOSITION:
    case WM_CUT: case WM_PASTE: case WM_CLEAR: case WM_UNDO:
    case WM_SETTEXT: case WM_SETFONT: case EM_SETCUEBANNER:
    case EM_SETSEL: case EM_REPLACESEL: case EM_SCROLLCARET:
        break;
    default:
        return;
    }

    // The fallback window paints its own caret. Still track composition so
    // the edit can leave Enter and Escape to the IME until it finishes.
    if (!layered) return;
    const HWND parent = GetParent(edit);
    const bool visible = parent && IsWindowVisible(edit) && !IsIconic(parent);
    const bool focused = visible && GetFocus() == edit && message != WM_KILLFOCUS &&
        message != WM_DESTROY && !(message == WM_SHOWWINDOW && !wParam);
    DWORD start = 0, end = 0;
    if (focused) SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    if (focused && !composing_ && start == end && message == WM_TIMER) {
        caretVisible_ = !caretVisible_;
    } else {
        if (timer_) KillTimer(edit, timer_);
        timer_ = 0;
        caretVisible_ = focused && !composing_ && start == end;
        if (caretVisible_) {
            const UINT blink = GetCaretBlinkTime();
            if (blink && blink != INFINITE) timer_ = SetTimer(edit, reinterpret_cast<UINT_PTR>(this), blink, nullptr);
        }
    }
    if (visible && message != WM_DESTROY) InvalidateRect(parent, nullptr, FALSE);
}

}  // namespace lume::remake
