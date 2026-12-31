#include "core/wallpaper/weather_effect.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace lume::wallpaper;

void Expect(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    try {
        WeatherEffectSettings defaults;
        Expect(defaults.mode == WeatherEffectMode::Off, "default mode");
        Expect(ValidWeatherEffectSettings(defaults), "default settings valid");

        WeatherEffectSettings snow{WeatherEffectMode::Snow, 1.25f, 0.8f, -0.35f};
        Expect(ValidWeatherEffectSettings(snow), "snow settings valid");
        const auto encoded = EncodeWeatherEffectSettings(snow);
        const auto decoded = DecodeWeatherEffectSettings(encoded);
        Expect(decoded.error.empty(), "round-trip decode");
        Expect(decoded.settings.mode == WeatherEffectMode::Snow, "round-trip mode");
        Expect(std::fabs(decoded.settings.intensity - snow.intensity) < 0.002f, "round-trip intensity");
        Expect(std::fabs(decoded.settings.speed - snow.speed) < 0.002f, "round-trip speed");
        Expect(std::fabs(decoded.settings.wind - snow.wind) < 0.002f, "round-trip wind");

        const auto invalid = DecodeWeatherEffectSettings(R"({"version":1,"mode":"hail"})");
        Expect(!invalid.error.empty() && invalid.settings.mode == WeatherEffectMode::Off,
               "unknown mode rejected");
        const auto range = DecodeWeatherEffectSettings(
            R"({"version":1,"mode":"rain","intensity":9,"speed":1,"wind":0})");
        Expect(!range.error.empty() && range.settings.mode == WeatherEffectMode::Off,
               "out-of-range values rejected");
        const auto normalized = NormalizeWeatherEffectSettings(
            {WeatherEffectMode::Rain, 99.0f, -3.0f, 7.0f});
        Expect(normalized.intensity == WeatherEffectMaxIntensity, "intensity clamped");
        Expect(normalized.speed == WeatherEffectMinSpeed, "speed clamped");
        Expect(normalized.wind == WeatherEffectMaxWind, "wind clamped");
        std::cout << "weather-effect ok\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "weather-effect failed: " << error.what() << "\n";
        return 1;
    }
}
