#pragma once
#include "apps/settings-shell/desktop_icons/desktop_icons_defaults.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "apps/shell/desktop_icons_session.h"

namespace lume::remake {
class DesktopIconsPage final : public SettingsPage {
public:
    static constexpr bool DefaultEnabled = DefaultDesktopIconsPreferences().enabled;
    explicit DesktopIconsPage(shell::DesktopIconsSession& session) : session_(session) {}
    labels::Text Error() const override;

private:
    void Build() override;
    void BuildAutoHide(const desktop_icons::Preferences&);
    SettingsRows::Commit Toggle(bool desktop_icons::Preferences::*field);
    bool Commit(desktop_icons::Preferences);
    shell::DesktopIconsSession& session_;
};
}
