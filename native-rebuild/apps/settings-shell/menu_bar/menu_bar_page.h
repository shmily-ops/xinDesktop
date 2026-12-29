#pragma once
#include "apps/settings-shell/menu_bar/menu_bar_controller.h"
#include "apps/settings-shell/ui/settings_page.h"

namespace lume::remake {
class MenuBarPage final : public SettingsPage {
public:
    explicit MenuBarPage(MenuBarController& controller) : controller_(controller) {}
    labels::Text Error() const override;
private:
    void Build() override;
    MenuBarController& controller_;
};
}
