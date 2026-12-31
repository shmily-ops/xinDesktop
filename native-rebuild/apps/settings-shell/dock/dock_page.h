#pragma once

#include "apps/settings-shell/dock/dock_controller.h"
#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/ui/settings_page.h"
#include <optional>

namespace lume::remake {

class DockPage final : public SettingsPage {
public:
    DockPage(DockController& dock, MaterialSettings& materials,
             std::optional<shell::DockSettingsSection> section = {})
        : dock_(dock), materials_(materials), section_(section) {}
    bool Capturing() const { return capture_ != Capture::None; }
    void Cancel(HWND hwnd) override;
    bool Click(HWND hwnd, PageBounds b, float x, float y) override;
    bool Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) override;
    labels::Text Error() const override;

private:
    void Build() override;
    bool Save(const dock::Preferences&);
    void StopCapture();
    std::wstring ShortcutName(unsigned code) const;
    enum class Capture { None, Summon, Launchpad };
    DockController& dock_;
    MaterialSettings& materials_;
    std::optional<shell::DockSettingsSection> section_;
    Capture capture_ = Capture::None;
    bool invalidShortcut_ = false;
};

} // namespace lume::remake
