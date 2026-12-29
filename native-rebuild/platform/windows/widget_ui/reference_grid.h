#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"
#include <algorithm>

namespace lume::platform::windows {
inline void DrawReferenceGrid(WidgetCanvas& c,float width,float height,float scale) {
    const float gap=std::max(6.f,10.f*scale);
    for(float x=gap;x<width;x+=gap)c.Line(x,0,x,height,0x303035,.055f,.5f*scale);
    for(float y=gap;y<height;y+=gap)c.Line(0,y,width,y,0x303035,.055f,.5f*scale);
}
}
