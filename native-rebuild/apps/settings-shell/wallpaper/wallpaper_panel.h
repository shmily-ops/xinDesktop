#pragma once

#include <windows.h>
#include <memory>
#include <string>

namespace lume::platform::windows::wallpaper { struct StaticImage; }
namespace lume::remake {
class SettingsCanvas;
class WallpaperController;

// A non-modal client of the gallery's controller. The bar owns the HWND, not
// the settings window (which may be hidden in the tray).
class WallpaperPanel final {
public:
    explicit WallpaperPanel(WallpaperController& controller);
    ~WallpaperPanel();
    void Configure(const std::string& cache, const SettingsCanvas* host);
    void Toggle(HWND bar, RECT screenRect, const std::string& language, bool animations);
    void Close();
    void DataChanged();
    HWND Handle() const;
    std::shared_ptr<const platform::windows::wallpaper::StaticImage> TitleCover();

private:
    struct View;
    WallpaperController& controller_;
    const SettingsCanvas* host_ = nullptr;
    std::string cache_;
    unsigned discoverySeed_ = 0;
    std::shared_ptr<const platform::windows::wallpaper::StaticImage> titleCover_;
    std::unique_ptr<View> view_;
};
} // namespace lume::remake
