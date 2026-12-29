#pragma once

#include "apps/settings-shell/ui/settings_page.h"
#include "platform/windows/calendar/calendar_todo_view.h"
#include <memory>

namespace lume::remake {
class DesktopWidgetController;

class TodoPage final : public SettingsPage {
public:
    using Capture = std::function<Microsoft::WRL::ComPtr<ID2D1Bitmap>(float)>;
    TodoPage(DesktopWidgetController&, float& scroll, Capture);
    ~TodoPage() override;
    static constexpr UINT_PTR DayTimer = 0x7465;
    void Show(HWND window) { window_ = window; }
    void Hide();
    bool Visible() const { return window_ != nullptr; }
    void RefreshClock();
    void SnapAnimations() override;
    void SetAnimationsEnabled(bool enabled) override;
    bool HasAnimations(MotionValue::TimePoint now) const override;
    void ReleaseGraphics() override { SnapAnimations(); }
    bool Hover(PageBounds, float x, float y);
    void Paint(SettingsCanvas&, PageBounds, bool focused) override;
    float Bottom(PageBounds) const override;
    bool Hit(PageBounds, float x, float y) const override;
    bool Click(HWND, PageBounds, float x, float y) override;
    bool Key(HWND, PageBounds, WPARAM key, float& scroll) override;
    labels::Text Error() const override { return error_; }

private:
    enum class View { List, Calendar, Matrix };
    enum class Period { Day, Week, Month };
    enum class Action { Tab, Add, Fold, PeriodMenu, Previous, Today, Next, Date, More, Task, Chip, Timed };
    struct Item {
        D2D1_RECT_F rect;
        Action action;
        size_t index = 0;
        std::optional<calendar::Date> day;
    };
    struct Data;
    void Build() override;
    void Group();
    void Layout(PageBounds) const;
    void LayoutCalendar(PageBounds) const;
    void LayoutTimeline(PageBounds) const;
    bool AddAt(PageBounds, float x, float y);
    int At(PageBounds, float x, float y) const;
    void Activate(Item item, bool check, std::optional<RECT> trigger = {});
    RECT Trigger(const Item& item, bool fixed) const;
    void Select(calendar::Date);
    void ChangePeriod(D2D1_RECT_F);
    void Transition(float direction, float top);
    void PaintCalendarHeader(SettingsCanvas&, PageBounds) const;
    void PaintGrid(SettingsCanvas&, PageBounds) const;
    void PaintDates(SettingsCanvas&, PageBounds) const;
    void PaintItems(SettingsCanvas&, PageBounds, bool focused, bool pinned) const;
    void PaintGroups(SettingsCanvas&, PageBounds) const;
    void PaintTask(SettingsCanvas&, const Item&) const;

    DesktopWidgetController& controller_;
    float& scroll_;
    Capture capture_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> outgoing_;
    MotionValue slide_{1.f}, hover_{0.f};
    std::array<bool, 2> collapsed_{};
    float direction_ = 0, transitionTop_ = 0;
    int hovered_ = -1;
    bool animated_ = true;
    HWND window_ = nullptr;
    View view_ = View::List;
    Period period_ = Period::Month;
    calendar::Date today_{}, selected_{};
    std::unique_ptr<Data> data_;
    int focus_ = -1;
    labels::Text error_ = labels::Empty;
};
}
