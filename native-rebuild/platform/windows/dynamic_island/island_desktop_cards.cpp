#include "platform/windows/dynamic_island/island_desktop_cards.h"
#include <algorithm>

namespace lume::platform::windows {
namespace {
std::uint64_t Stamp(const SYSTEMTIME& t, bool seconds) {
    const std::uint64_t date=(t.wYear*13ull+t.wMonth)*32+t.wDay;
    return ((date*24+t.wHour)*60+t.wMinute)*60+(seconds?t.wSecond:0);
}
}
void IslandDesktopCards::Clock(WidgetCanvas& canvas, WidgetRect bounds, clock::Style style,
        const SYSTEMTIME& time, const clock::Weather& weather, unsigned dpi, float alpha) {
    dpi=std::clamp(dpi,96u,192u);
    const std::array<std::uint64_t,3> key{clock::Index(style),dpi,Stamp(time,clock::ShowsSeconds(style))};
    if(!clockFrame_.bitmap||clockFrame_.key!=key) {
        if(!clock_)clock_=std::make_unique<ClockRenderer>();
        if(clock::UsesWeather(style))clock_->SetWeather(weather);
        ClockBitmap frame;
        auto appearance=clock::DefaultProfiles()[clock::Index(style)];
        appearance.material=clock::kMaterialNone;
        if(!clock_->Render(style,appearance,time,dpi,frame))return;
        clockFrame_={std::make_shared<WidgetBitmap>(WidgetBitmap{frame.width,frame.height,std::move(frame.pixels)}),key};
    }
    canvas.ImageFrame(clockFrame_.bitmap,bounds,alpha,true);
}
void IslandDesktopCards::Calendar(WidgetCanvas& canvas, WidgetRect bounds, calendar::Theme style,
        const SYSTEMTIME& time, unsigned dpi, float alpha) {
    dpi=std::clamp(dpi,96u,192u);
    const auto index=calendar::ThemeProfileIndex(style);
    const bool progress=style==calendar::Theme::Remaining||style==calendar::Theme::Progress;
    const std::array<std::uint64_t,3> key{static_cast<std::uint64_t>(index),dpi,
        Stamp(time,false)/(progress?60:86400)};
    if(!calendarFrame_.bitmap||calendarFrame_.key!=key) {
        if(!calendar_)calendar_=std::make_unique<CalendarRenderer>();
        calendar::Preferences preferences;
        preferences.theme=style;
        calendar::CalendarModel model({time.wYear,time.wMonth,time.wDay},style);
        CalendarBitmap frame;
        CalendarRenderState view;
        view.foregroundOnly=true;
        if(!calendar_->Render(preferences,model,dpi,frame,view))return;
        calendarFrame_={std::make_shared<WidgetBitmap>(WidgetBitmap{frame.width,frame.height,std::move(frame.pixels)}),key};
    }
    canvas.ImageFrame(calendarFrame_.bitmap,bounds,alpha,true);
}
void IslandDesktopCards::InvalidateWeather() {
    if(clockFrame_.key[0]==clock::Index(clock::Style::Gradient))clockFrame_.bitmap.reset();
}
void IslandDesktopCards::Retain(bool clock, bool calendar) {
    if(!clock){clockFrame_={};clock_.reset();}
    if(!calendar){calendarFrame_={};calendar_.reset();}
}
}
