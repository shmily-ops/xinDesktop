#pragma once
#include "apps/settings-shell/ui/navigation.h"
#include "apps/settings-shell/ui/settings_rows.h"

namespace lume::remake {

class GuidedTour {
public:
    enum class Action { None, Next, Back, Skip, Target, Directory, Chapters, Choose, Enable };
    void Initialize(std::string marker);
    bool Pending() const { return pending_; }
    bool Active() const { return active_; }
    bool Moving(MotionValue::TimePoint now) const { return entry_.Active(now); }
    static float CardHeight(float height) { return height < 510 ? 166.f : 188.f; }
    float Progress(MotionValue::TimePoint now) const { return entry_.Value(now); }
    void Snap() { entry_.Snap(1.f); }
    void Start(bool animate, bool automatic);
    void End();
    Page Current() const;
    GuideAnchor Anchor() const;
    bool Jump(Page page, bool animate);
    void Move(Action action, bool animate);
    Action Key(WPARAM key, bool shift);
    void Pointer(float x, float y) { keyboard_ = false; Hover(x,y); if (hover_ < tileCount_) selection_ = hover_; }
    bool Hover(float x, float y);
    Action Hit(float x, float y) const;
    void Paint(SettingsCanvas&, std::string_view language, float width, float height,
               float sidebar, D2D1_RECT_F target, bool preview, MotionValue::TimePoint now);
private:
    enum class View { Modules, Chapters, Lesson };
    void Enter(View view, std::size_t index, bool animate);
    void MarkSeen();
    void PaintDirectory(SettingsCanvas&, std::string_view, float, float, float, float);
    std::string marker_;
    bool pending_ = false, active_ = false, keyboard_ = false;
    View view_ = View::Modules;
    std::size_t module_ = 0, index_ = 0;
    Action focus_ = Action::Next;
    MotionValue entry_{1.f};
    struct Frame {
        D2D1_RECT_F spot{};
        float x = 0, y = 0, dot = 0;
    } from_, painted_;
    float direction_ = 1;
    bool placed_ = false;
    D2D1_RECT_F target_{}, next_{}, back_{}, skip_{}, directory_{}, chapters_{}, enable_{};
    std::array<D2D1_RECT_F, 12> tiles_{};
    std::size_t tileCount_ = 0, selection_ = 0, hover_ = 0;
    std::array<bool, 12> completed_{};
};
}
