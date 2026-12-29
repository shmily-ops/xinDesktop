#pragma once
#include "core/menu_bar/menu_bar.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include <cmath>
#include <vector>

namespace lume::platform::windows::menu_bar_appearance {
struct Appearance {
    std::uint32_t background = 0x53585d, foreground = 0xffffff;
    float opacity = .90f;
    bool dark = true, sampled = false;
};
inline constexpr float TransparentHitOpacity = 1.f / 255.f;
inline float Luminance(std::uint32_t color) {
    const auto linear = [](unsigned value) {
        const float channel = value / 255.f;
        return channel <= .04045f ? channel / 12.92f : std::pow((channel + .055f) / 1.055f, 2.4f);
    };
    return .2126f * linear((color >> 16) & 255) + .7152f * linear((color >> 8) & 255) + .0722f * linear(color & 255);
}
inline float Contrast(std::uint32_t a, std::uint32_t b) {
    const auto first = Luminance(a), second = Luminance(b);
    return (std::max(first, second) + .05f) / (std::min(first, second) + .05f);
}
inline Appearance ResolveAutomatic(const WindowsThemeColors& theme, const std::vector<std::uint32_t>& samples,
    bool wallpaperBehindBar) {
    Appearance result;
    result.dark = theme.dark;
    result.background = theme.background;
    result.foreground = theme.foreground;
    result.opacity = theme.dark ? .70f : .58f;
    if (!wallpaperBehindBar || samples.empty()) return result;
    const auto candidate = [&](bool dark) {
        Appearance item;
        item.dark = dark; item.sampled = true;
        item.background = dark ? 0x202124u : 0xf3f3f3u;
        item.foreground = dark ? 0xffffffu : 0x17191du;
        for (unsigned step = 0; step <= 54; ++step) {
            item.opacity = .18f + step * .01f;
            if (std::all_of(samples.begin(), samples.end(), [&](auto color) {
                return Contrast(item.foreground, BlendThemeColor(color & 0xffffffu, item.background, item.opacity)) >= 4.5f;
            })) return item;
        }
        item.opacity = .72f;
        return item;
    };
    const auto dark = candidate(true), light = candidate(false);
    if (std::abs(dark.opacity - light.opacity) < .025f) return theme.dark ? dark : light;
    return dark.opacity < light.opacity ? dark : light;
}
inline Appearance Resolve(const WindowsThemeColors& theme, const std::vector<std::uint32_t>& samples,
    bool wallpaperBehindBar = true, menu_bar::Material material = menu_bar::Material::Automatic) {
    if (material == menu_bar::Material::Automatic) return ResolveAutomatic(theme, samples, wallpaperBehindBar);
    Appearance result;
    if (material == menu_bar::Material::Transparent) {
        result.opacity = TransparentHitOpacity;
        result.dark = theme.dark;
        result.foreground = theme.foreground;
        if (wallpaperBehindBar && !samples.empty()) {
            float white = 21.f, black = 21.f, light = 0.f;
            for (const auto color : samples) {
                white = std::min(white, Contrast(0xffffff, color));
                black = std::min(black, Contrast(0x17191d, color));
                light += Luminance(color);
            }
            result.dark = std::abs(white-black) < .01f
                ? light / static_cast<float>(samples.size()) < .35f : white > black;
            result.foreground = result.dark ? 0xffffffu : 0x17191du;
            result.sampled = true;
        }
        return result;
    }
    // Readable solid fallback when the shared frosted material is unavailable.
    // Without work-area reservation, application content can pass under the
    // bar. Wallpaper colors cannot establish contrast for that content.
    if (!wallpaperBehindBar || samples.empty()) return result;
    const auto candidate = [&](bool dark) {
        Appearance item;
        item.dark = dark; item.sampled = true;
        item.foreground = dark ? 0xffffffu : 0x17191du;
        for (unsigned step = 0; step <= 58; ++step) {
            item.opacity = .32f + step * .01f;
            if (std::all_of(samples.begin(), samples.end(), [&](auto color) {
                return Contrast(item.foreground, BlendThemeColor(color & 0xffffffu, item.background, item.opacity)) >= 4.5f;
            })) return item;
        }
        item.opacity = 2.f; // This foreground cannot cover every sampled color.
        return item;
    };
    const auto dark = candidate(true), light = candidate(false);
    if (std::abs(dark.opacity - light.opacity) < .025f) return dark;
    return dark.opacity < light.opacity ? dark : light;
}
inline std::uint32_t AccentColor(std::uint32_t rgb) {
    return 0x08000000u | ((rgb & 255u) << 16) | (rgb & 0xff00u) | ((rgb >> 16) & 255u);
}
}
