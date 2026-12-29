#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"

namespace lume::remake {
class PopoverGlass final {
public:
    static constexpr float Margin = 16.f;
    static Microsoft::WRL::ComPtr<ID2D1PathGeometry> Outline(SettingsCanvas&, D2D1_RECT_F body,
        bool pointsToStart, float tip, bool horizontalEdge, D2D1_POINT_2F& tipPosition);
    bool Prepare(SettingsCanvas& canvas, const RECT& screen, bool pointsToStart, float tip, bool horizontalEdge = false);
    D2D1_POINT_2F TipPosition() const { return tipPosition_; }
    void Paint(SettingsCanvas& canvas) const;

private:
    D2D1_POINT_2F tipPosition_{};
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> outline_;
    Microsoft::WRL::ComPtr<ID2D1BitmapBrush> backdrop_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> sheen_;
};
}
