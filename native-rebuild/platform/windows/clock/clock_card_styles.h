#pragma once
#include "core/clock/clock_types.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include <windows.h>

namespace lume::platform::windows {
void DrawClockCardStyle(WidgetCanvas&,clock::Style,const clock::Appearance&,const SYSTEMTIME&,
                       float width,float height,const clock::Weather&);
}
