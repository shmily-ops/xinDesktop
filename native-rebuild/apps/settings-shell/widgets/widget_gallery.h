#pragma once
#include "apps/settings-shell/widgets/desktop_widget_component.h"
#include "core/ui/page_bridge.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include <memory>
#include <string_view>
#include <vector>

namespace lume::remake {
struct WidgetGalleryEntry {
    DesktopWidgetComponent component;
    int style;
    ui::PageCommand command;
    labels::Text name;
    // 1 time, 2 productivity, 3 everyday.
    int category;
    bool Square() const;
};
const std::vector<WidgetGalleryEntry>& WidgetGalleryEntries();
class WidgetGalleryPreview final {
public:
    WidgetGalleryPreview();
    ~WidgetGalleryPreview();
    bool Render(const WidgetGalleryEntry&, unsigned dpi, platform::windows::WidgetBitmap&,
                bool foregroundOnly = false);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
