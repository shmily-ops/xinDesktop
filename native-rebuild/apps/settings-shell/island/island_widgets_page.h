#pragma once
#include "apps/settings-shell/island/island_controller.h"
#include "apps/settings-shell/island/island_compact_editor.h"
#include "apps/settings-shell/ui/settings_page.h"
#include <array>
#include <functional>
#include <utility>

namespace lume::remake {

class IslandWidgetsPage final : public SettingsPage {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    using Widget = dynamic_island::ExpandedWidget;
public:
    IslandWidgetsPage(IslandController& island, const ComPtr<IWICImagingFactory>& imaging,
                      std::function<void()> requireMembership = {})
        : island_(island), imaging_(imaging), compactEditor_(island, imaging),
          requireMembership_(std::move(requireMembership)) {}
    void Paint(SettingsCanvas&, PageBounds, bool focused) override;
    float Bottom(PageBounds) const override;
    bool Hit(PageBounds, float x, float y) const override;
    bool Click(HWND, PageBounds, float x, float y) override;
    bool Drag(HWND, PageBounds, float x, float y, bool finish) override;
    bool Dragging() const override;
    void Cancel(HWND) override;
    bool Key(HWND, PageBounds, WPARAM key, float& scroll) override;
    labels::Text Error() const override { return expanded_ ? interactionMessage_ : compactEditor_.Error(); }
    void ReleaseGraphics() override;
    bool HasAnimations(MotionValue::TimePoint now) const override;
    void SnapAnimations() override;
    void SetAnimationsEnabled(bool enabled) override;

private:
    struct Layout {
        static constexpr float top = 64.5f, tab = 82.f;
        static constexpr float tagInset = 10.f, tagGap = 7.f, tagHeight = 30.f, tagPitch = 36.f;
        float center = 0.f, width = 0.f, height = 0.f, bottom = 0.f, panels = 0.f;
        std::size_t selectedCount = 0, availableCount = 0;
        bool english;
        Layout(PageBounds b, std::size_t selected, std::size_t available, bool english = false);
        bool Tabs(float x, float y) const;
        D2D1_RECT_F Panel(bool selected) const;
        D2D1_RECT_F Tag(bool selected, std::size_t index) const;
        bool StackedCategories() const { return english && width < 550.f; }
        D2D1_RECT_F Category(std::size_t index) const;
        D2D1_RECT_F Style(std::size_t index, std::size_t count) const;
        float StylesTop() const;
        float StylesBottom(std::size_t count) const;
    };
    struct ComponentHit {
        Widget widget{};
        std::size_t selectedIndex = 0;
        bool selected = false;
    };
    // Keep each tag's last painted position, even when its index changes.
    // Coordinates are in grid steps so resizing keeps the animation aligned.
    struct TagMotion {
        MotionValue column, row, lift;
        float x = 0, y = 0, elevation = 0;
        void Advance(float targetX, float targetY, bool held, bool animate, MotionValue::TimePoint);
        bool Active(MotionValue::TimePoint) const;
    };
    struct StyleTile {
        ComPtr<ID2D1Bitmap> image;
        MotionValue check;
        float checked = 0.f;
    };
    struct StyleGroup {
        MotionValue visibility;
        float weight = 0.f;
        std::vector<StyleTile> tiles;
        bool Active(MotionValue::TimePoint) const;
    };
    D2D1_RECT_F VisibleTag(const Layout&, std::size_t index) const;
    std::size_t PreviewSlot(std::size_t index) const;
    void ResetTags();
    void Build() override;
    void PrepareImages(SettingsCanvas&);
    void SetExpanded(bool expanded);
    bool Commit(const platform::windows::IslandDisplay& next);
    bool ComponentAt(PageBounds, float x, float y, ComponentHit&) const;
    int CategoryIndex() const;
    void SelectCategory(int index);
    int CurrentStyle(Widget widget) const;
    bool ChooseStyle(int index, bool navigating = false);
    int StyleControlAt(const Layout&, float x, float contentY) const;
    void KeepFocusVisible(PageBounds, float& scroll) const;
    std::vector<Widget> AvailableWidgets() const;
    std::vector<Widget> KeyboardWidgets() const;
    void DrawComponents(SettingsCanvas&, const Layout& box, PageBounds, bool focused);
    void DrawStyles(SettingsCanvas&, const Layout& box, bool focused);
    void DrawStyleTiles(SettingsCanvas&, const Layout&, Widget, StyleGroup&, bool focused, MotionValue::TimePoint);
    ComPtr<ID2D1Bitmap> DecodeResource(SettingsCanvas&, int resourceId);
    D2D1_RECT_F PreviewBounds(const Layout& box, const ComPtr<ID2D1Bitmap>& bitmap,
        bool expanded, float transitionOffset = 0.f) const;
    IslandController& island_;
    const ComPtr<IWICImagingFactory>& imaging_;
    IslandCompactEditor compactEditor_;
    std::function<void()> requireMembership_;
    std::uint64_t weatherRevision_ = 0;
    ComPtr<ID2D1Bitmap> backdrop_, foreground_, compactForeground_, clockIcon_;
    Widget styleWidget_ = Widget::Clock;
    std::array<StyleGroup, dynamic_island::ExpandedWidgetIds.size()> styleGroups_{};
    MotionValue categoryMotion_;
    float paintedCategory_ = 0.f;
    platform::windows::IslandDisplay display_;
    MotionValue previewTransition_{1.f};
    float paintedExpansion_ = 1.f;
    labels::Text interactionMessage_ = labels::Empty;
    std::string frameLanguage_;
    std::array<TagMotion, dynamic_island::ExpandedWidgetIds.size()> tagMotion_{};
    std::size_t floatingWidget_ = static_cast<std::size_t>(-1);
    std::size_t dragIndex_ = static_cast<std::size_t>(-1), dragTargetIndex_ = 0;
    float dragStartX_ = 0.f, dragStartY_ = 0.f;
    float grabX_ = 0.f, grabY_ = 0.f, dragColumn_ = 0.f, dragRow_ = 0.f;
    int keyboardFocus_ = -2;
    bool expanded_ = true, keyboard_ = false;
    bool animationsEnabled_ = true;
    bool dragMoved_ = false, dropAllowed_ = false;
};

} // namespace lume::remake
