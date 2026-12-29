#pragma once
#include "apps/settings-shell/ui/settings_page.h"
#include "apps/settings-shell/wallpaper/wallpaper_playlist.h"
#include "platform/windows/wallpaper/thumbnail_loader.h"
#include <utility>

namespace lume::remake {

class WallpaperSettingsPage final : public SettingsPage {
public:
    WallpaperSettingsPage(WallpaperController& controller, WallpaperPlaylist& playlist,
                          std::function<void()> add)
        : controller_(controller), playlist_(playlist), add_(std::move(add)) {}
    void Configure(HWND owner, UINT imageReady, const std::string& coverDirectory);
    void CommitInterval() { rows_.CommitInterval(); }
    void DataChanged();
    // The gallery owns its cache for the duration of the settings window.
    void SetCoverViewport(float targetWidth, const platform::windows::wallpaper::ThumbnailLoader* gallery) {
        coverViewport_ = targetWidth;
        gallery_ = gallery;
    }
    bool Hover(PageBounds, float x, float y);
    bool Wheel(PageBounds, float x, float y, float delta);
    void Paint(SettingsCanvas&, PageBounds, bool focused) override;
    float Bottom(PageBounds) const override;
    bool Hit(PageBounds, float x, float y) const override;
    bool Click(HWND, PageBounds, float x, float y) override;
    bool Dragging() const override { return held_ >= 0 || SettingsPage::Dragging(); }
    bool Drag(HWND, PageBounds, float x, float y, bool finish) override;
    bool Key(HWND, PageBounds, WPARAM key, float& scroll) override;
    void Cancel(HWND) override;
    void ReleaseGraphics() override;
    void SetAnimationsEnabled(bool enabled) override { animate_ = enabled; }
    void SnapAnimations() override { position_.Snap(position_.Target()); }
    bool HasAnimations(MotionValue::TimePoint now) const override { return position_.Active(now); }
    labels::Text Error() const override {
        return *listError_.simplified ? listError_ : SettingsPage::Error();
    }

private:
    struct Layout;
    void Build() override;
    void PaintList(SettingsCanvas&, const Layout&, bool focused);
    void PaintItem(SettingsCanvas&, int index, D2D1_RECT_F, bool focused, bool floating);
    void Remove(int index);
    void Move(int from, int to);
    void KeepVisible(PageBounds, float& scroll);
    int Count() const { return static_cast<int>(playlist_.Get().ids.size()); }
    WallpaperController& controller_;
    WallpaperPlaylist& playlist_;
    std::function<void()> add_;
    HWND owner_ = nullptr;
    UINT imageReady_ = 0;
    std::string coverDirectory_;
    platform::windows::wallpaper::ThumbnailLoader images_;
    const platform::windows::wallpaper::ThumbnailLoader* gallery_ = nullptr;
    float coverViewport_ = 0.f;
    MotionValue position_{0.f}; // Scrolling in rows keeps the first visible item stable across resizes.
    static constexpr int None = -2, Add = -1;
    int hover_ = None, focus_ = None, held_ = None, target_ = None;
    std::string heldId_;
    float pressX_ = 0, pressY_ = 0, dx_ = 0, dy_ = 0;
    float pointerX_ = -1.f, pointerY_ = -1.f;
    bool animate_ = true, moving_ = false;
    labels::Text listError_ = labels::Empty;
};
}
