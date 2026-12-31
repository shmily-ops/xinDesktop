#include "core/wallpaper/weather_effect.h"

#include "vendor/nlohmann/json.hpp"

#include <algorithm>
#include <cmath>

namespace lume::wallpaper {
namespace {
using Json = nlohmann::json;

bool FiniteInRange(float value, float minimum, float maximum) {
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool ValidMode(WeatherEffectMode mode) {
    return mode == WeatherEffectMode::Off || mode == WeatherEffectMode::Snow ||
           mode == WeatherEffectMode::Rain;
}
}

bool ValidWeatherEffectSettings(const WeatherEffectSettings& settings) {
    return ValidMode(settings.mode) &&
           FiniteInRange(settings.intensity, WeatherEffectMinIntensity, WeatherEffectMaxIntensity) &&
           FiniteInRange(settings.speed, WeatherEffectMinSpeed, WeatherEffectMaxSpeed) &&
           FiniteInRange(settings.wind, WeatherEffectMinWind, WeatherEffectMaxWind);
}

WeatherEffectSettings NormalizeWeatherEffectSettings(WeatherEffectSettings settings) {
    if (!ValidMode(settings.mode)) settings.mode = WeatherEffectMode::Off;
    if (!std::isfinite(settings.intensity)) settings.intensity = 1.0f;
    if (!std::isfinite(settings.speed)) settings.speed = 1.0f;
    if (!std::isfinite(settings.wind)) settings.wind = 0.0f;
    settings.intensity = std::clamp(settings.intensity, WeatherEffectMinIntensity,
                                    WeatherEffectMaxIntensity);
    settings.speed = std::clamp(settings.speed, WeatherEffectMinSpeed, WeatherEffectMaxSpeed);
    settings.wind = std::clamp(settings.wind, WeatherEffectMinWind, WeatherEffectMaxWind);
    return settings;
}

std::string EncodeWeatherEffectSettings(const WeatherEffectSettings& settings) {
    const auto value = NormalizeWeatherEffectSettings(settings);
    const char* mode = value.mode == WeatherEffectMode::Snow ? "snow" :
                       value.mode == WeatherEffectMode::Rain ? "rain" : "off";
    Json json = Json::object();
    json["version"] = 1;
    json["mode"] = mode;
    json["intensity"] = std::round(value.intensity * 1000.0f) / 1000.0f;
    json["speed"] = std::round(value.speed * 1000.0f) / 1000.0f;
    json["wind"] = std::round(value.wind * 1000.0f) / 1000.0f;
    return json.dump();
}

WeatherEffectDecodeResult DecodeWeatherEffectSettings(std::string_view text) {
    WeatherEffectDecodeResult result;
    try {
        const auto json = Json::parse(text.begin(), text.end());
        if (!json.is_object()) {
            result.error = "invalid-object";
            return result;
        }
        if (json.contains("version") && (!json.at("version").is_number_integer() ||
                                         json.at("version").get<int>() != 1)) {
            result.error = "unsupported-version";
            return result;
        }
        const auto mode = json.value("mode", std::string("off"));
        if (mode == "snow") result.settings.mode = WeatherEffectMode::Snow;
        else if (mode == "rain") result.settings.mode = WeatherEffectMode::Rain;
        else if (mode == "off") result.settings.mode = WeatherEffectMode::Off;
        else {
            result.error = "invalid-mode";
            return result;
        }
        result.settings.intensity = json.value("intensity", 1.0f);
        result.settings.speed = json.value("speed", 1.0f);
        result.settings.wind = json.value("wind", 0.0f);
        if (!ValidWeatherEffectSettings(result.settings)) {
            result.error = "out-of-range";
            result.settings = {};
            return result;
        }
        return result;
    } catch (...) {
        result.error = "invalid-json";
        result.settings = {};
        return result;
    }
}

}  // namespace lume::wallpaper
