#pragma once
#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "platform/windows/organizer/menu_style_settings.h"

namespace lume::remake {

class MaterialPage final : public SettingsPage {
public:
    explicit MaterialPage(MaterialSettings& settings,
                          lume::platform::windows::MenuStyleSettings& menuStyle)
        : settings_(settings), menuStyle_(menuStyle) {}

    D2D1_RECT_F GuideTarget(PageBounds bounds, GuideAnchor a) const override {
        if (kind_ == MaterialKind::Frosted && a.group == 1 && a.row == 4) a.row = 1;
        return rows_.GuideTarget(bounds, a);
    }

private:
    void Build() override;
    void MenuStyleRows();
    void CancelPreview() override { settings_.CancelPreview(); }

    MaterialSettings& settings_;
    lume::platform::windows::MenuStyleSettings& menuStyle_;
    MaterialKind kind_ = MaterialKind::Liquid;
};

}  // namespace lume::remake
