#pragma once

#include <string>
#include <string_view>

namespace lume::wallpaper {

enum class WeatherEffectMode { Off = 0, Snow = 1, Rain = 2 };

struct WeatherEffectSettings {
    WeatherEffectMode mode = WeatherEffectMode::Off;
    float intensity = 1.0f;
    float speed = 1.0f;
    float wind = 0.0f;

    bool operator==(const WeatherEffectSettings& other) const {
        return mode == other.mode && intensity == other.intensity &&
               speed == other.speed && wind == other.wind;
    }
    bool operator!=(const WeatherEffectSettings& other) const { return !(*this == other); }
};

inline constexpr float WeatherEffectMinIntensity = 0.4f;
inline constexpr float WeatherEffectMaxIntensity = 1.6f;
inline constexpr float WeatherEffectMinSpeed = 0.5f;
inline constexpr float WeatherEffectMaxSpeed = 1.8f;
inline constexpr float WeatherEffectMinWind = -1.0f;
inline constexpr float WeatherEffectMaxWind = 1.0f;

bool ValidWeatherEffectSettings(const WeatherEffectSettings& settings);
WeatherEffectSettings NormalizeWeatherEffectSettings(WeatherEffectSettings settings);

std::string EncodeWeatherEffectSettings(const WeatherEffectSettings& settings);
struct WeatherEffectDecodeResult {
    WeatherEffectSettings settings;
    std::string error;
};
WeatherEffectDecodeResult DecodeWeatherEffectSettings(std::string_view json);

}  // namespace lume::wallpaper
