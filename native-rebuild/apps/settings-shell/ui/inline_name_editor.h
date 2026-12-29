#pragma once
#include "apps/settings-shell/ui/search_surface.h"
#include "apps/settings-shell/ui/settings_rows.h"

namespace lume::remake {

// The settings window hosts one transient EDIT. Its text and IME stay native;
// the field background and actions are part of the original settings row.
class InlineNameEditor final {
public:
    using Save = std::function<labels::Text(const std::wstring&)>;
    bool Begin(HWND owner, float center, const std::wstring& text, Save save, PageBounds bounds,
               HFONT font, int lineHeight, bool layered, bool numeric = false);
    void Layout(PageBounds bounds, HFONT font, int lineHeight);
    void Paint(SettingsCanvas& ui, PageBounds bounds) const;
    void Composite(HDC dc, UINT32* pixels, int width, int height) const;
    bool Click(float x, float y);
    void Cancel();
    void Wait();
    void Complete(labels::Text error);
    HWND Handle() const { return edit_; }
    bool Waiting() const { return waiting_; }
    labels::Text Error() const { return error_; }

private:
    static LRESULT CALLBACK Subclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void Submit();
    HWND edit_ = nullptr;
    SearchSurface surface_;
    Save save_;
    labels::Text error_ = labels::Empty;
    float center_ = 0, left_ = 0, right_ = 0, y_ = 0;
    bool layered_ = true, waiting_ = false, numeric_ = false;
};
}
