#pragma once

#include "apps/settings-shell/ui/settings_page.h"
#include "core/application_settings/application_settings.h"
#include <functional>
#include <utility>

namespace lume::remake {

class PerformancePage final : public SettingsPage {
public:
    using Settings = application_settings::Preferences::PerformanceSettings;
    PerformancePage(const Settings& current, std::function<bool(const Settings&)> save)
        : current_(current), save_(std::move(save)) {}
    void SetStatus(bool busy, labels::Text error = labels::Empty);
    labels::Text Error() const override;
    bool Hit(PageBounds b, float x, float y) const override;
    bool Click(HWND hwnd, PageBounds b, float x, float y) override;
    bool Key(HWND hwnd, PageBounds b, WPARAM key, float& scroll) override;

private:
    void Build() override;
    bool Save(const Settings& next);

    const Settings& current_;
    std::function<bool(const Settings&)> save_;
    bool busy_ = false;
    labels::Text statusError_ = labels::Empty;
};

} // namespace lume::remake
