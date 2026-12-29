#pragma once

#include "apps/settings-shell/mouse/mouse_appearance_controller.h"
#include "apps/settings-shell/ui/settings_page.h"

#include <array>
#include <utility>

namespace lume::remake {

// The two retired Windows packs are still recognized for restoration only.
inline constexpr std::size_t VisibleCursorPacks = mouse::ThemeCount - 2;
inline constexpr std::size_t MouseStyleCount = VisibleCursorPacks + 2;

class MouseAppearancePage final : public SettingsPage {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
public:
    explicit MouseAppearancePage(mouse::MouseAppearanceController& controller) : controller_(controller) {}
    void SetMemberRequiredCallback(std::function<void()> callback) { memberRequired_ = std::move(callback); }
    bool Wheel(PageBounds bounds, float x, float y, float delta);
    void Paint(SettingsCanvas& canvas, PageBounds bounds, bool focused) override;
    float Bottom(PageBounds bounds) const override;
    D2D1_RECT_F GuideTarget(PageBounds bounds, GuideAnchor anchor) const override;
    bool Hit(PageBounds bounds, float x, float y) const override;
    bool Click(HWND hwnd, PageBounds bounds, float x, float y) override;
    bool Drag(HWND hwnd, PageBounds bounds, float x, float y, bool finish) override;
    bool Key(HWND hwnd, PageBounds bounds, WPARAM key, float& scroll) override;
    void Cancel(HWND hwnd) override;
    bool HasAnimations(MotionValue::TimePoint now) const override;
    void SnapAnimations() override;
    void SetAnimationsEnabled(bool enabled) override;
    void ReleaseGraphics() override;
    labels::Text Error() const override;

protected:
    void Build() override;

private:
    float GridPosition() const;
    void LayoutRows(PageBounds bounds);
    void KeepVisible(PageBounds bounds, float& scroll);
    void LoadPreviews(SettingsCanvas& canvas, PageBounds bounds);
    ComPtr<ID2D1Bitmap> LoadPreview(SettingsCanvas& canvas, mouse::Theme theme, unsigned skin) const;
    bool SelectStyle(mouse::Theme theme, bool toggle = false);
    bool Checked(mouse::Theme theme) const;
    bool ResetDefaults();

    mouse::MouseAppearanceController& controller_;
    std::function<void()> memberRequired_;
    std::optional<mouse::Theme> activeTheme_;
    std::optional<mouse::Theme> pointerTheme_;
    std::array<ComPtr<ID2D1Bitmap>, MouseStyleCount> previews_{};
    std::array<unsigned, MouseStyleCount> previewSkins_{};
    std::array<MotionValue, MouseStyleCount> selectionMotion_{};
    MotionValue position_{0.f};
    unsigned previewSize_ = 0;
    int keyboardFocus_ = -1;
    bool keyboard_ = false;
    bool canReset_ = false;
    bool animationsEnabled_ = true;
};

} // namespace lume::remake
