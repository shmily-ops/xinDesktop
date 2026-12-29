#pragma once

#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "apps/settings-shell/widgets/time_widget_controller.h"

namespace lume::remake {

class TimeWidgetPage final : public SettingsPage {
public:
    TimeWidgetPage(TimeWidgetController& controller, MaterialSettings& materials)
        : controller_(controller), materials_(materials) {}

    labels::Text Error() const override;

private:
    void Build() override;
    bool Apply(lume::ui::PageCommand command);
    bool SelectInstance(int oneBasedIndex);

    TimeWidgetController& controller_;
    MaterialSettings& materials_;
};

}  // namespace lume::remake
