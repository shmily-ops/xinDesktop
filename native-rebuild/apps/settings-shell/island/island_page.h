#pragma once
#include "apps/settings-shell/island/island_controller.h"
#include "apps/settings-shell/ui/settings_page.h"

namespace lume::remake {

class IslandPage final : public SettingsPage {
public:
    IslandPage(IslandController& island, std::function<void()> openWidgets, std::function<void()> openFeatures)
        : island_(island), openWidgets_(std::move(openWidgets)), openFeatures_(std::move(openFeatures)) {}

private:
    void Build() override;
    IslandController& island_;
    std::function<void()> openWidgets_, openFeatures_;
};
}
