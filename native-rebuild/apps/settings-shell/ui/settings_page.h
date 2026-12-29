#pragma once
#include "apps/settings-shell/ui/settings_rows.h"

namespace lume::remake {
// Keep page-specific state out of the host's input and scrolling paths.
class SettingsPage {
public:
    virtual ~SettingsPage() = default;
    void Refresh(std::string_view language) {
        if (Dragging()) return;
        if (language_ != language) language_ = language;
        rows_.Clear();
        rebuild_ = false;
        Build();
    }
    virtual void Cancel(HWND hwnd) {
        const bool dragging = rows_.Dragging();
        rows_.Cancel(hwnd);
        if (dragging) CancelPreview();
    }
    virtual void SnapAnimations() {}
    virtual void SetAnimationsEnabled(bool) {}
    virtual bool HasAnimations(MotionValue::TimePoint) const { return false; }
    virtual void ReleaseGraphics() {}
    void Leave(HWND hwnd) { Cancel(hwnd); rows_.Clear(); ReleaseGraphics(); }
    virtual void Paint(SettingsCanvas& canvas, PageBounds b, bool focused) {
        rows_.Paint(canvas, b, language_, focused);
    }
    virtual float Bottom(PageBounds) const { return rows_.Bottom(); }
    virtual D2D1_RECT_F GuideTarget(PageBounds b, GuideAnchor a) const { return rows_.GuideTarget(b, a); }
    void SetGuidePreview(bool preview) {
        if (guidePreview_ == preview) return;
        guidePreview_ = preview;
        Refresh(language_);
    }
    virtual bool Hit(PageBounds b, float x, float y) const { return rows_.Hit(b, x, y); }
    virtual bool Dragging() const { return rows_.Dragging(); }
    virtual bool Click(HWND hwnd, PageBounds b, float x, float y) {
        const bool handled = rows_.Click(hwnd, b, x, y);
        if (rebuild_ || rows_.NeedsRefresh()) Refresh(language_);
        return handled;
    }
    virtual bool Drag(HWND hwnd, PageBounds b, float x, float y, bool finish) {
        (void)y;
        return rows_.Drag(hwnd, b, x, finish);
    }
    virtual bool Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) {
        if (key == VK_ESCAPE) { Cancel(hwnd); return true; }
        const bool handled = rows_.Key(hwnd, b, key, scroll);
        if (rebuild_ || rows_.NeedsRefresh()) Refresh(language_);
        return handled;
    }
    void SetError(bool error) { rows_.SetError(error); }
    virtual labels::Text Error() const { return rows_.Error(); }

protected:
    virtual void Build() = 0;
    virtual void CancelPreview() {}
    void RebuildAfterCommit() { rebuild_ = true; }
    bool guidePreview_ = false;
    SettingsRows rows_;
    std::string language_;

private:
    bool rebuild_ = false;
};
}
