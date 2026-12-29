#pragma once
#include "apps/settings-shell/ui/settings_page.h"
#include "core/ui/page_bridge.h"
#include <memory>

namespace lume::remake {
class DesktopWidgetController;

class LocationPage final : public SettingsPage {
public:
    explicit LocationPage(DesktopWidgetController& controller) : controller_(controller) {}
    void ReleaseGraphics() override { locations_.reset(); }
    static std::wstring DisplayName(const std::string& city, std::string_view language);
private:
    struct Locations;
    void Build() override;
    bool Apply(ui::PageCommand command);
    DesktopWidgetController& controller_;
    std::shared_ptr<Locations> locations_;
    std::string locationId_;
    std::wstring province_, city_;
};
}
