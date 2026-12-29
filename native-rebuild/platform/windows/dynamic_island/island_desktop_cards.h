#pragma once
#include "platform/windows/calendar/calendar_renderer.h"
#include "platform/windows/clock/clock_renderer.h"
#include "platform/windows/widget_ui/widget_canvas.h"

namespace lume::platform::windows {
// Retain one foreground per visible card so music animation doesn't rerender
// the date and clocks. The island supplies the shared material behind them.
class IslandDesktopCards {
public:
    void Clock(WidgetCanvas&, WidgetRect, clock::Style, const SYSTEMTIME&, const clock::Weather&, unsigned dpi, float alpha);
    void Calendar(WidgetCanvas&, WidgetRect, calendar::Theme, const SYSTEMTIME&, unsigned dpi, float alpha);
    void InvalidateWeather();
    void Retain(bool clock, bool calendar);
private:
    struct Frame {
        std::shared_ptr<const WidgetBitmap> bitmap;
        std::array<std::uint64_t,3> key{};
    };
    std::unique_ptr<ClockRenderer> clock_;
    std::unique_ptr<CalendarRenderer> calendar_;
    Frame clockFrame_,calendarFrame_;
};
}
