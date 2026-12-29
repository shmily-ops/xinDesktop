#include "apps/settings-shell/ui/inline_name_editor.h"
#include "apps/settings-shell/resource.h"
#include <commctrl.h>
#include <cmath>
#include <utility>

namespace lume::remake {
namespace {
constexpr float CancelInset = 51.f, SaveInset = 20.f, FieldInset = 71.f;
constexpr int EditLimit = 256; // Validate Unicode code points, not UTF-16 units, on submit.
}

bool InlineNameEditor::Begin(HWND owner, float center, const std::wstring& text, Save save,
                             PageBounds bounds, HFONT font, int lineHeight, bool layered, bool numeric) {
    Cancel();
    numeric_=numeric;
    edit_ = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL |
        (numeric ? ES_NUMBER | ES_CENTER : 0),
        0, 0, 0, 0, owner, reinterpret_cast<HMENU>(IDC_REMAKE_NAME), GetModuleHandleW(nullptr), nullptr);
    if (!edit_) return false;
    if (!SetWindowSubclass(edit_, Subclass, 1, reinterpret_cast<DWORD_PTR>(this))) {
        Cancel();
        return false;
    }
    center_ = center;
    layered_ = layered;
    save_ = std::move(save);
    SendMessageW(edit_, EM_SETLIMITTEXT, EditLimit, 0);
    Layout(bounds, font, lineHeight);
    ShowWindow(edit_, SW_SHOWNA);
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    InvalidateRect(owner, nullptr, FALSE);
    return true;
}

void InlineNameEditor::Layout(PageBounds b, HFONT font, int lineHeight) {
    if (!edit_) return;
    left_ = numeric_ ? b.right-98 : b.left + 106;
    right_ = b.right;
    y_ = center_ - b.scroll;
    const auto dpi = GetDpiForWindow(GetParent(edit_));
    const auto px = [dpi](float dip) { return std::lround(dip * dpi / 96.f); };
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    const auto x = px(left_ + 8);
    SetWindowPos(edit_, HWND_TOP, x, px(y_) - lineHeight / 2, px(right_ - (numeric_ ? 10.f : FieldInset) - 8) - x,
        lineHeight, SWP_NOACTIVATE);
}

void InlineNameEditor::Paint(SettingsCanvas& c, PageBounds b) const {
    if (!edit_ || waiting_) return;
    const float cy = center_, end = b.right - (numeric_ ? 10.f : FieldInset);
    const Palette p;
    c.FillRect(left_ - 1, cy - 15, b.right - 6, cy + 15, p.card);
    c.FillRoundRect(left_, cy - 13, end, cy + 13, 7, p.white);
    const bool invalid = *error_.simplified != 0;
    c.DrawRoundRect(left_, cy - 13, end, cy + 13, 7,
        invalid ? D2D1::ColorF(0xD74646) : D2D1::ColorF(0x3478F6, .74f), 1.6f);
    if (numeric_) return;
    const auto cross = b.right - CancelInset, tick = b.right - SaveInset;
    c.FillEllipse(cross, cy, 10.5f, 10.5f, D2D1::ColorF(0xE5E5EA));
    c.FillEllipse(tick, cy, 10.5f, 10.5f, p.selected);
    c.SetBrush(D2D1::ColorF(0x55555D));
    for (const float d : {-3.2f, 3.2f})
        c.target->DrawLine({cross-3.2f, cy-d}, {cross+3.2f, cy+d}, c.brush.Get(), 1.6f);
    c.SetBrush(p.white);
    c.target->DrawLine({tick-4.6f, cy}, {tick-1.2f, cy+3.3f}, c.brush.Get(), 1.8f);
    c.target->DrawLine({tick-1.8f, cy+3.3f}, {tick+4.6f, cy-3.4f}, c.brush.Get(), 1.8f);
}

void InlineNameEditor::Composite(HDC dc, UINT32* pixels, int width, int height) const {
    if (edit_ && !waiting_) surface_.Draw(edit_, dc, pixels, width, height);
}

bool InlineNameEditor::Click(float x, float y) {
    if (!edit_ || waiting_) return false;
    if (std::abs(y - y_) <= 15 && x >= left_ && x <= right_) {
        if (numeric_) SetFocus(edit_);
        else if (std::abs(x - (right_ - SaveInset)) <= 14) Submit();
        else if (std::abs(x - (right_ - CancelInset)) <= 14) Cancel();
        else SetFocus(edit_);
        return true;
    }
    if (numeric_) {
        Submit();
        return edit_ != nullptr;
    }
    Cancel();
    return false;
}

void InlineNameEditor::Cancel() {
    if (!edit_) return;
    const auto edit = edit_;
    const auto owner = GetParent(edit);
    edit_ = nullptr;
    waiting_ = false;
    save_ = {};
    error_ = labels::Empty;
    if (GetFocus() == edit && IsWindowVisible(owner)) SetFocus(owner);
    DestroyWindow(edit);
    InvalidateRect(owner, nullptr, FALSE);
}

void InlineNameEditor::Wait() {
    if (!edit_) return;
    waiting_ = true;
    error_ = labels::Empty;
    SetFocus(GetParent(edit_));
    ShowWindow(edit_, SW_HIDE);
}

void InlineNameEditor::Complete(labels::Text error) {
    if (!edit_) return;
    if (!*error.simplified) { Cancel(); return; }
    waiting_ = false;
    error_ = error;
    ShowWindow(edit_, SW_SHOWNA);
    SetFocus(edit_);
    InvalidateRect(GetParent(edit_), nullptr, FALSE);
}

void InlineNameEditor::Submit() {
    if (!edit_ || waiting_ || !save_) return;
    wchar_t text[EditLimit + 1]{};
    GetWindowTextW(edit_, text, EditLimit + 1);
    const auto save = save_; // Saving may synchronously refresh or close this editor.
    error_ = labels::Empty;
    const auto result = save(text);
    if (edit_ && !waiting_ && !*error_.simplified) Complete(result);
}

LRESULT CALLBACK InlineNameEditor::Subclass(HWND edit, UINT msg, WPARAM key, LPARAM data,
                                           UINT_PTR id, DWORD_PTR context) {
    auto& self = *reinterpret_cast<InlineNameEditor*>(context);
    if (!self.surface_.Composing() && (key == VK_RETURN || key == VK_ESCAPE || key == VK_TAB)) {
        if (msg == WM_KEYDOWN) {
            if (key == VK_RETURN || (key == VK_TAB && self.numeric_)) self.Submit();
            else {
                const auto owner = GetParent(edit);
                self.Cancel();
                if (key == VK_TAB) SendMessageW(owner, WM_KEYDOWN, key, data);
            }
            return 0;
        }
        if (msg == WM_CHAR) return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(edit, Subclass, id);
    if (msg == WM_CHAR || msg == WM_PASTE || msg == WM_CUT || msg == WM_CLEAR ||
        msg == WM_SETTEXT || msg == WM_IME_COMPOSITION || (msg == WM_KEYDOWN && key == VK_DELETE))
        self.error_ = labels::Empty;
    const auto result = DefSubclassProc(edit, msg, key, data);
    self.surface_.OnMessage(edit, msg, key, self.layered_);
    return result;
}
}
