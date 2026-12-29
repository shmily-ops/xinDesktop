#pragma once

#include "apps/settings-shell/ui/settings_page.h"
#include "apps/settings-shell/widgets/desktop_widget_component.h"
#include "core/ui/page_bridge.h"

#include <deque>
#include <memory>
#include <string>

namespace lume::remake {

class DesktopWidgetController;
class MaterialSettings;

class DesktopWidgetPage final : public SettingsPage {
public:
    DesktopWidgetPage(DesktopWidgetComponent component, DesktopWidgetController& controller,
        MaterialSettings& materials, std::function<void(float)> editTitle, std::function<void()> openLocation)
        : component_(component), controller_(controller), materials_(materials),
          editTitle_(std::move(editTitle)), openLocation_(std::move(openLocation)) {}

    labels::Text Error() const override;
    bool Drag(HWND hwnd, PageBounds b, float x, float y, bool finish) override;

private:
    using Command = lume::ui::PageCommand;
    struct Builder;
    void Build() override;
    bool Commit(bool ok);
    bool Apply(Command command);
    labels::Text Caption(std::wstring value);

    DesktopWidgetComponent component_;
    DesktopWidgetController& controller_;
    MaterialSettings& materials_;
    std::function<void(float)> editTitle_;
    std::function<void()> openLocation_;
    // Row labels are non-owning; keep dynamic captions alive until Refresh clears the rows.
    std::deque<std::wstring> captions_;
    labels::Text status_ = labels::Empty;
};

} // namespace lume::remake
