#pragma once
#include "apps/settings-shell/island/island_controller.h"
#include "apps/settings-shell/island/compact_widget_catalog.h"
#include "apps/settings-shell/ui/settings_rows.h"
#include <array>

namespace lume::remake {
class IslandCompactEditor final {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    using Widget = dynamic_island::CompactWidget;
public:
    IslandCompactEditor(IslandController& island, const ComPtr<IWICImagingFactory>&)
        : island_(island) {}
    void Refresh(std::string_view language);
    void InvalidateWeather();
    void Paint(SettingsCanvas&, PageBounds, float top, bool focused);
    float Bottom(PageBounds, float top) const;
    bool Hit(PageBounds, float top, float x, float y) const;
    bool Click(HWND, PageBounds, float top, float x, float y);
    bool Drag(HWND, PageBounds, float top, float x, float y, bool finish);
    bool Key(HWND, PageBounds, float top, WPARAM key, float& scroll);
    bool Dragging() const { return dragIndex_ >= 0; }
    void Cancel(HWND);
    void ReleaseGraphics();
    void SnapAnimations();
    void SetAnimationsEnabled(bool);
    bool HasAnimations(MotionValue::TimePoint) const;
    labels::Text Error() const { return error_; }

private:
    struct Card {
        Widget widget;
        D2D1_RECT_F bounds;
    };
    struct Section {
        int group;
        float top;
        std::size_t count;
    };
    struct Layout {
        float left, right, width, bottom;
        int columns;
        D2D1_RECT_F panel, filter;
        std::array<D2D1_RECT_F, 2> tags;
        std::vector<Section> sections;
        std::vector<Card> cards;
    };
    struct TagMotion {
        MotionValue x, y, lift;
        float paintedX = 0.f, paintedY = 0.f, elevation = 0.f;
        bool Active(MotionValue::TimePoint now) const;
    };
    struct Thumbnail {
        ComPtr<ID2D1Bitmap> image;
        bool attempted = false;
    };
    Layout Measure(PageBounds, float top) const;
    const std::vector<Widget>& Catalog() const;
    std::vector<Widget> ReadSelection() const;
    bool Commit(std::vector<Widget>);
    bool Activate(Widget);
    void ActivateCard(const Layout&, int index);
    int SelectionAt(const Layout&, float x, float y) const;
    int CardAt(const Layout&, float x, float y) const;
    D2D1_RECT_F VisibleTag(const Layout&, int index) const;
    void PaintCard(SettingsCanvas&, Widget, D2D1_RECT_F, bool selected = false);
    void PaintTag(SettingsCanvas&, const Layout&, int index, bool focused);
    void PaintThumbnail(SettingsCanvas&, Widget, D2D1_RECT_F);
    void KeepFocusVisible(const Layout&, PageBounds, float& scroll) const;
    IslandController& island_;
    std::string language_;
    std::vector<Widget> selected_;
    std::array<TagMotion, 31> tagMotion_{};
    std::array<Thumbnail, 31> thumbnails_{};
    labels::Text error_ = labels::Empty;
    int category_ = 0, focus_ = -1;
    int dragIndex_ = -1, dragTarget_ = 0, floatingId_ = -1;
    float startX_ = 0.f, startY_ = 0.f, grabX_ = 0.f, grabY_ = 0.f;
    float dragX_ = 0.f, dragY_ = 0.f;
    bool moved_ = false, dropAllowed_ = false, keyboard_ = false, animationsEnabled_ = true;
};
}  // namespace lume::remake
