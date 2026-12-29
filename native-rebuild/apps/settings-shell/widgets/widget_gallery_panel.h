#pragma once
#include "apps/settings-shell/widgets/widget_gallery.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>

namespace lume::platform::windows::wallpaper { struct StaticImage; }
namespace lume::remake {
class SettingsCanvas;
class WidgetGalleryPanel final {
public:
    WidgetGalleryPanel();
    ~WidgetGalleryPanel();
    void SetMembership(bool member, std::function<void()> requestMembership);
    void Configure(const SettingsCanvas*, std::function<bool(const WidgetGalleryEntry&)>,
        std::function<void()>,
        std::function<std::shared_ptr<const platform::windows::wallpaper::StaticImage>()> titleCover = {});
    void Toggle(HWND bar, RECT anchor, const std::string& language, bool animations);
    void Close();
    HWND Handle() const;
private:
    struct View;
    const SettingsCanvas* host_ = nullptr;
    std::function<bool(const WidgetGalleryEntry&)> add_;
    std::function<void()> catalog_;
    bool member_ = false;
    std::function<void()> requestMembership_;
    std::function<std::shared_ptr<const platform::windows::wallpaper::StaticImage>()> titleCover_;
    std::unique_ptr<View> view_;
};
}
