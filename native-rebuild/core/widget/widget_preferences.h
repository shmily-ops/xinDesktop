#pragma once
#include <string>
namespace lume::widget {
// Only geometry and common appearance; each feature owns its own file/lifecycle.
struct Preferences {
    bool enabled=false,locked=false,frosted=false,placed=false;
    bool transparent=false;  // No material or hover pane; draw directly over the desktop.
    bool solid=false;  // "普通": an opaque panel without glass.
    int panelColor=0x2c2c2e;  // RGB of the solid panel.
    int x=0,y=0,width=400,height=190;
    bool acrylic=false;
    int textColor=0xffffff;
    int style=1;  // Optional feature style, bounded by the feature's Limits.
};
// fitToScreen: the first-run default size shrinks on small displays
// (window::FitScale); sizes the user has set are kept.
struct Limits {
    int defaultWidth=400,defaultHeight=190,minWidth=320,minHeight=152,maxWidth=720,maxHeight=720;
    bool fitToScreen=false;
    bool percentSize=false;
    int maxStyle=1;
    bool defaultFrosted=false;
};
// Only widgets with a size slider move to the 1.1.8 size basis. Other
// windows sharing this codec (including the island and notes) stay on v1.
constexpr Limits PercentSizing(Limits limits) { limits.percentSize=true;return limits; }
constexpr Limits DesktopWidgetLimits(Limits limits) {
    limits.defaultFrosted=true;
    return PercentSizing(limits);
}
inline constexpr int MinScalePercent=50,MaxScalePercent=300;
Preferences Defaults(Limits);
inline Preferences DefaultAppearance(const Preferences& current, Limits limits) {
    auto next = Defaults(limits);
    next.enabled = current.enabled;
    next.locked = current.locked;
    next.placed = current.placed;
    next.x = current.x;
    next.y = current.y;
    return next;
}
bool Valid(const Preferences&,Limits);
// A live window measured on a display with another DPI can come out a pixel
// outside the limits; clamp it before saving so enabling cannot fail.
Preferences Clamped(Preferences,Limits);
int ScalePercent(const Preferences&,int defaultWidth);
int ScalePercent(const Preferences&,int defaultWidth,int defaultHeight);
Preferences Scaled(Preferences,int percent,int defaultWidth,Limits);
// Set a common scale against an explicit baseline width and height. Unlike
// the legacy overload, this restores the baseline aspect ratio at every step,
// so 100% always means exactly the same window size.
Preferences Scaled(Preferences,int percent,int defaultWidth,int defaultHeight,Limits);
bool Decode(const std::string&,Preferences&,Limits,bool* migratedSize=nullptr);
bool Encode(const Preferences&,std::string&,Limits);
}
