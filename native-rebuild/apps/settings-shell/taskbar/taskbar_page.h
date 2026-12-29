#pragma once

#include "apps/settings-shell/taskbar/taskbar_controller.h"
#include "apps/settings-shell/ui/settings_page.h"

namespace lume::remake {

class TaskbarPage final : public SettingsPage {
public:
    explicit TaskbarPage(TaskbarController& controller) : controller_(controller) {}
    labels::Text Error() const override;
    bool Hit(PageBounds, float x, float y) const override;
    bool Click(HWND, PageBounds, float x, float y) override;
    bool Key(HWND, PageBounds, WPARAM, float& scroll) override;

private:
    void Build() override;
    TaskbarController& controller_;
};
} // namespace lume::remake
