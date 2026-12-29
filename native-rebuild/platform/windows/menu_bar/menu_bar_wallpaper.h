#pragma once
#include "platform/windows/material/wallpaper_pixels.h"
#include "platform/windows/wallpaper/static_image.h"
#include <atomic>

namespace lume::platform::windows::menu_bar_wallpaper {
struct Sample { RECT monitor{}; UINT dpi = 96; std::vector<std::uint32_t> colors; };
inline std::vector<std::uint32_t> ProjectColors(RECT monitor, UINT dpi, RECT virtualScreen,
    DESKTOP_WALLPAPER_POSITION mode, std::uint32_t background, const wallpaper::StaticImage& image) {
    if (!dpi || IsRectEmpty(&monitor) || !image.sourceWidth || !image.sourceHeight || !image.width || !image.height ||
        image.pixels.size() != std::size_t(image.width) * image.height) return {};
    std::vector<std::uint32_t> colors;
    const auto area = mode == DWPOS_SPAN ? virtualScreen : monitor;
    const double areaWidth = double(area.right) - area.left, areaHeight = double(area.bottom) - area.top;
    if (areaWidth <= 0 || areaHeight <= 0) return {};
    double width = image.sourceWidth, height = image.sourceHeight;
    if (mode == DWPOS_STRETCH) { width = areaWidth; height = areaHeight; }
    else if (mode == DWPOS_FIT || mode == DWPOS_FILL || mode == DWPOS_SPAN) {
        const auto scale = mode == DWPOS_FIT ? std::min(areaWidth / width, areaHeight / height) :
            std::max(areaWidth / width, areaHeight / height);
        width *= scale; height *= scale;
    }
    const bool tiled = mode == DWPOS_TILE;
    const auto xs = lume_glass::wallpaper_pixels::Axis(monitor.left,
        double(monitor.right) - monitor.left, 64,
        area.left + (tiled ? 0 : (areaWidth - width) / 2), width, image.width, tiled);
    const auto ys = lume_glass::wallpaper_pixels::Axis(monitor.top,
        30. * dpi / 96., 3,
        area.top + (tiled ? 0 : (areaHeight - height) / 2), height, image.height, tiled);
    colors.reserve(xs.size() * ys.size());
    for (const auto& y : ys) for (const auto& x : xs) {
        if (!x.inside || !y.inside) { colors.push_back(background); continue; }
        const auto* top = image.pixels.data() + std::size_t(y.first) * image.width;
        const auto* bottom = image.pixels.data() + std::size_t(y.next) * image.width;
        colors.push_back(lume_glass::wallpaper_pixels::Mix(
            lume_glass::wallpaper_pixels::Mix(top[x.first], top[x.next], x.blend),
            lume_glass::wallpaper_pixels::Mix(bottom[x.first], bottom[x.next], x.blend), y.blend));
    }
    return colors;
}
// One bounded, read-only wallpaper sample per selected monitor. The worker
// owns its COM apartment. No screen pixels, WGC session or image atlas exists.
inline void Read(std::vector<Sample>& screens, const std::atomic<bool>& cancel) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDesktopWallpaper> desktop;
    if (FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&desktop)))) return;
    DESKTOP_WALLPAPER_POSITION mode = DWPOS_FILL;
    COLORREF color = GetSysColor(COLOR_BACKGROUND);
    desktop->GetPosition(&mode); desktop->GetBackgroundColor(&color);
    const auto background = lume_glass::wallpaper_pixels::Opaque(color);
    const RECT virtualScreen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
        GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    for (auto& sample : screens) {
        if (cancel.load()) return;
        std::wstring path;
        UINT count = 0;
        bool selected = false;
        if (SUCCEEDED(desktop->GetMonitorDevicePathCount(&count))) for (UINT i = 0; i < count; ++i) {
            PWSTR device = nullptr;
            if (FAILED(desktop->GetMonitorDevicePathAt(i, &device)) || !device) continue;
            RECT bounds{};
            const bool match = desktop->GetMonitorRECT(device, &bounds) == S_OK && EqualRect(&bounds, &sample.monitor);
            if (match) selected = lume_glass::wallpaper_pixels::Path(desktop.Get(), device, path) == S_OK;
            CoTaskMemFree(device);
            if (match) break;
        }
        if (!selected) continue;
        if (path.empty()) { sample.colors.assign(1, background); continue; }
        // Decorative adaptation must never recall a cloud file or wait for
        // a network drive. Keep all retained image pixels below 128 x 128.
        if (path.size() < 3 || path[1] != L':' || path[2] != wchar_t(92) ||
            GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) continue;
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS))) continue;
        wallpaper::StaticImage image;
        std::string error;
        if (wallpaper::LoadStaticImage(path, nullptr, 128, 128, false, &cancel, image, error) !=
            wallpaper::StaticImageLoad::Loaded || !image.sourceWidth || !image.sourceHeight ||
            !image.width || !image.height) continue;
        sample.colors = ProjectColors(sample.monitor, sample.dpi, virtualScreen, mode, background, image);
    }
}
}
