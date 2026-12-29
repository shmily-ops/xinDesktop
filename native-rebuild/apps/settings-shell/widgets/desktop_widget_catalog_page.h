#pragma once

#include "apps/settings-shell/ui/settings_page.h"
#include "apps/settings-shell/widgets/desktop_widget_component.h"

#include <functional>
#include <utility>

namespace lume::remake {

class DesktopWidgetCatalogPage final : public SettingsPage {
public:
    DesktopWidgetCatalogPage(std::function<void(DesktopWidgetComponent)> open,
        std::function<bool(DesktopWidgetComponent)> enabled,
        std::function<bool(DesktopWidgetComponent, bool)> toggle)
        : open_(std::move(open)), enabled_(std::move(enabled)), toggle_(std::move(toggle)) {}

    float Bottom(PageBounds bounds) const override;
    D2D1_RECT_F GuideTarget(PageBounds, GuideAnchor) const override;
    void Paint(SettingsCanvas& canvas, PageBounds bounds, bool focused) override;
    bool Hit(PageBounds bounds, float x, float y) const override;
    bool Click(HWND hwnd, PageBounds bounds, float x, float y) override;
    bool Key(HWND hwnd, PageBounds bounds, WPARAM key, float& scroll) override;

private:
    void Build() override {}
    bool Activate(int index, bool toggle);

    std::function<void(DesktopWidgetComponent)> open_;
    std::function<bool(DesktopWidgetComponent)> enabled_;
    std::function<bool(DesktopWidgetComponent, bool)> toggle_;
    int focused_ = -1;
    bool switchFocus_ = false;
};

}  // namespace lume::remake
