#pragma once

#include "core/wallpaper/weather_effect.h"

#include <memory>
#include <string>

namespace lume::platform::windows::wallpaper {

// Renders one transparent D3D11 composition surface per visible monitor and
// places it in Lume's bottom desktop band (above the wallpaper, under widgets
// and the Dock). The renderer owns its own thread so the settings UI and the
// wallpaper actor never block on composition or GPU work.
class WeatherEffectOverlay final {
public:
    WeatherEffectOverlay();
    ~WeatherEffectOverlay();
    WeatherEffectOverlay(const WeatherEffectOverlay&) = delete;
    WeatherEffectOverlay& operator=(const WeatherEffectOverlay&) = delete;

    bool Start(const lume::wallpaper::WeatherEffectSettings& settings);
    void Update(const lume::wallpaper::WeatherEffectSettings& settings);
    void Stop();
    bool Running() const;
    std::wstring LastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace lume::platform::windows::wallpaper
