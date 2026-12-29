#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include "platform/windows/widget_ui/LumeWidgetColorPicker.h"
#include <optional>
#include <string_view>
#include <utility>

namespace lume::remake {
// The widget's existing transaction commits the color only after Done.
class WidgetColorPanel final {
public:
    static constexpr int Width = 316, Height = 592;
    WidgetColorPanel(LumeWidgetColor initial, COLORREF defaults);
    LumeWidgetColor Value() const { return color_; }
    bool Draw(SettingsCanvas&, std::string_view language);
    std::optional<bool> Mouse(HWND, UINT message, float x, float y);
    std::optional<bool> Key(HWND, WPARAM);
    bool Dirty() { return std::exchange(dirty_, false); }
private:
    enum Part { Field, Hue, Alpha, Format, Swatches, Hex, Copy, Done, Reset, Close, Count, None, Confirm };
    Part Hit(float x, float y) const;
    void Set(LumeWidgetColor);
    void Update();
    void Drag(float x, float y);
    void Select(int index);
    void BeginEdit();
    bool ConfirmEdit();
    void Insert(std::wstring text);
    void Type(HWND, WPARAM);
    std::optional<bool> Activate(HWND, Part);
    std::wstring Code() const;
    LumeWidgetColor color_{}, defaults_{};
    double hue_ = 0, saturation_ = 0, brightness_ = 0;
    Part down_ = None, hover_ = None, focus_ = None;
    int selected_ = 0;
    bool rgb_ = false, dirty_ = true, copied_ = false, editing_ = false;
    std::wstring input_;
    int anchor_ = 0, caret_ = 0;
    float pressX_ = 0;
};
}
