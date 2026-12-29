#pragma once
#include "core/countdown/countdown_event.h"
#include "platform/windows/widget_ui/widget_canvas.h"
namespace lume::platform::windows {
// The first three styles use white by default.
//   1 (320x152 strip) centred: the title and what is counted, the number, the date
//   2 (152x152 square) the same, centred on a square
//   3 (152x152 square) set to the left, the number in the accent colour
//   4 wide with an accent header and optional grid
struct CountdownLook {
    int style=1, color=0xffffff, alpha=255, accent=0xffffff, accentAlpha=255;
    bool grid=true,customColor=false,customAccent=false;
    int BaseColor() const { return style==4&&!customColor?0x303035:color; }
    int AccentColor() const { return style==4&&!customAccent?0x007aff:accent; }
};
inline constexpr int kCountdownStyles=4;
inline constexpr int kCountdownSquare=152;
constexpr bool CountdownIsSquare(int style){return style==2||style==3;}
void DrawCountdown(WidgetCanvas&,float width,float height,const countdown::Reading&,const CountdownLook&);
// "还有", "已过去" or "就是今天" for a reading.
std::wstring CountdownLead(const countdown::Reading&);
std::wstring CountdownDate(calendar::Date);
}
