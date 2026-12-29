#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"

namespace lume::platform::windows {
struct VinylRecord {
    std::shared_ptr<const WidgetBitmap> cover;
    float progress=0, degrees=0;
    bool square=false, loaded=false, playing=false;
};
void DrawVinylRecord(WidgetCanvas&, WidgetRect platter, float designScale, const VinylRecord&, float opacity=1);
}
