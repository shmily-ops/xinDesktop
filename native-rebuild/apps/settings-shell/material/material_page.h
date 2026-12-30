#pragma once
#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "platform/windows/organizer/menu_style_settings.h"

namespace lume::remake {

class MaterialPage final : public SettingsPage {
public:
    explicit MaterialPage(MaterialSettings& settings,
                          lume::platform::windows::MenuStyleSettings&)
        : settings_(settings) {}

private:
    void Build() override;
    void CancelPreview() override { settings_.CancelPreview(); }

    MaterialSettings& settings_;
    MaterialKind kind_ = MaterialKind::Liquid;
};

}  // namespace lume::remake
