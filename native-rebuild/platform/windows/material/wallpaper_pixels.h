#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lume_glass {
struct WallpaperPixels {
    unsigned width = 0, height = 0;
    std::vector<std::uint32_t> bgra;
};

namespace wallpaper_pixels {
using Microsoft::WRL::ComPtr;
constexpr unsigned MaxEdge = 2560;

inline std::uint32_t Opaque(COLORREF color) {
    return 0xff000000u | (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
}

struct Image {
    // Layout is based on the original, display-oriented pixel dimensions.
    // Decoding at a smaller resolution must not shrink tiles or centered art.
    unsigned width = 0, height = 0;
    WallpaperPixels decoded;
};

inline unsigned Orientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> metadata;
    if (FAILED(frame->GetMetadataQueryReader(&metadata))) return 1;
    for (const auto* tag : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
        PROPVARIANT value{};
        const HRESULT result = metadata->GetMetadataByName(tag, &value);
        const unsigned code = value.vt == VT_UI2 ? value.uiVal : value.vt == VT_UI4 ? value.ulVal : 0;
        PropVariantClear(&value);
        if (SUCCEEDED(result) && code >= 1 && code <= 8) return code;
    }
    return 1;
}

inline bool Decode(const std::wstring& path, std::uint32_t background, Image& image) {
    // Never block a render worker on a disconnected network share or cloud recall.
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\' ||
        GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) return false;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)))
        return false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) ||
        !w || !h || w > 65535 || h > 65535 || std::uint64_t(w) * h > 128ull * 1024 * 1024) return false;
    const auto orientation = Orientation(frame.Get());
    const bool swap = orientation >= 5;
    const double scale = (std::min)(1., double(MaxEdge) / (std::max)(w, h));
    const auto dw = (std::max)(1u, static_cast<unsigned>(std::lround(w * scale)));
    const auto dh = (std::max)(1u, static_cast<unsigned>(std::lround(h * scale)));
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
            nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    IWICBitmapSource* source = converter.Get();
    ComPtr<IWICBitmapScaler> scaler;
    if (dw != w || dh != h) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source, dw, dh, WICBitmapInterpolationModeFant))) return false;
        source = scaler.Get();
    }
    WallpaperPixels pixels{swap ? dh : dw, swap ? dw : dh, {}};
    pixels.bgra.resize(std::size_t(dw) * dh);
    // Read small bands instead of materializing a second full rotated bitmap.
    constexpr unsigned rows = 32;
    std::vector<std::uint32_t> band(std::size_t(dw) * rows);
    for (unsigned top = 0; top < dh; top += rows) {
        const unsigned count = (std::min)(rows, dh - top);
        WICRect rect{0, int(top), int(dw), int(count)};
        if (FAILED(source->CopyPixels(&rect, dw * 4, dw * count * 4, reinterpret_cast<BYTE*>(band.data())))) return false;
        for (unsigned y = top; y < top + count; ++y) for (unsigned x = 0; x < dw; ++x) {
            auto color = band[(y - top) * dw + x];
            const unsigned remaining = 255 - (color >> 24);
            if (remaining) {
                for (unsigned shift : {0u, 8u, 16u})
                    color += ((((background >> shift) & 255u) * remaining + 127) / 255) << shift;
            }
            unsigned u = swap ? y : x, v = swap ? x : y;
            if (orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7) u = pixels.width - 1 - u;
            if (orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8) v = pixels.height - 1 - v;
            pixels.bgra[v * pixels.width + u] = color | 0xff000000u;
        }
    }
    image = {swap ? h : w, swap ? w : h, std::move(pixels)};
    return true;
}

// Project from physical desktop coordinates, including negative monitor origins.
// A sample is taken at the center of each output texel, even on a reduced 4K display.
struct Sample { unsigned first = 0, next = 0, blend = 0; bool inside = false; };
inline std::vector<Sample> Axis(double origin, double length, unsigned count, double start,
                                double extent, unsigned pixels, bool tiled) {
    std::vector<Sample> result(count);
    for (unsigned i = 0; i < count; ++i) {
        double uv = (origin + (i + .5) * length / count - start) / extent;
        if (tiled) uv -= std::floor(uv);
        if (uv < 0 || uv >= 1) continue;
        const double location = std::clamp(uv * pixels - .5, 0., double(pixels - 1));
        const auto first = static_cast<unsigned>(location);
        result[i] = {first, (std::min)(first + 1, pixels - 1),
            static_cast<unsigned>(std::lround((location - first) * 256)), true};
    }
    return result;
}

inline std::uint32_t Mix(std::uint32_t a, std::uint32_t b, unsigned amount) {
    const auto pair = [amount](unsigned u, unsigned v) {
        return ((((u & 0xff00ffu) * (256 - amount) + (v & 0xff00ffu) * amount) + 0x800080u) >> 8) & 0xff00ffu;
    };
    return pair(a, b) | (pair(a >> 8, b >> 8) << 8);
}

inline WallpaperPixels Project(RECT monitor, RECT desktop, DESKTOP_WALLPAPER_POSITION mode,
                               std::uint32_t background, const Image& image) {
    const double w = double(monitor.right) - monitor.left, h = double(monitor.bottom) - monitor.top;
    if (w <= 0 || h <= 0) return {};
    const double scale = (std::min)(1., double(MaxEdge) / (std::max)(w, h));
    WallpaperPixels out;
    out.width = (std::max)(1u, static_cast<unsigned>(std::lround(w * scale)));
    out.height = (std::max)(1u, static_cast<unsigned>(std::lround(h * scale)));
    out.bgra.resize(std::size_t(out.width) * out.height, background);
    if (!image.width || !image.height) return out;
    const RECT area = mode == DWPOS_SPAN && !IsRectEmpty(&desktop) ? desktop : monitor;
    const double aw = double(area.right) - area.left, ah = double(area.bottom) - area.top;
    double width = image.width, height = image.height;
    if (mode == DWPOS_STRETCH) { width = aw; height = ah; }
    if (mode == DWPOS_FIT || mode == DWPOS_FILL || mode == DWPOS_SPAN) {
        const double zoom = mode == DWPOS_FIT ? (std::min)(aw / width, ah / height)
                                             : (std::max)(aw / width, ah / height);
        width *= zoom;
        height *= zoom;
    }
    const bool tile = mode == DWPOS_TILE;
    const auto& p = image.decoded;
    const auto xs = Axis(monitor.left, w, out.width, area.left + (tile ? 0 : (aw - width) / 2), width, p.width, tile);
    const auto ys = Axis(monitor.top, h, out.height, area.top + (tile ? 0 : (ah - height) / 2), height, p.height, tile);
    for (unsigned y = 0; y < out.height; ++y) {
        const auto& sy = ys[y];
        if (!sy.inside) continue;
        const auto* top = p.bgra.data() + sy.first * p.width;
        const auto* bottom = p.bgra.data() + sy.next * p.width;
        for (unsigned x = 0; x < out.width; ++x) {
            const auto& sx = xs[x];
            if (!sx.inside) continue;
            out.bgra[y * out.width + x] = Mix(Mix(top[sx.first], top[sx.next], sx.blend),
                Mix(bottom[sx.first], bottom[sx.next], sx.blend), sy.blend);
        }
    }
    return out;
}

inline HRESULT Path(IDesktopWallpaper* desktop, const wchar_t* device, std::wstring& path) {
    PWSTR text = nullptr;
    const auto result = desktop->GetWallpaper(device, &text);
    path = text ? text : L"";
    CoTaskMemFree(text);
    return result;
}

inline Image Read(RECT monitor, RECT desktop, DESKTOP_WALLPAPER_POSITION& mode, std::uint32_t& background) {
    Image image;
    ComPtr<IDesktopWallpaper> shell;
    bool shared = EqualRect(&monitor, &desktop) != FALSE;
    std::wstring selected;
    if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) {
        COLORREF color{};
        if (SUCCEEDED(shell->GetBackgroundColor(&color))) background = Opaque(color);
        shell->GetPosition(&mode);
        UINT count = 0;
        if (SUCCEEDED(shell->GetMonitorDevicePathCount(&count))) for (UINT i = 0; i < count; ++i) {
            PWSTR device = nullptr;
            if (FAILED(shell->GetMonitorDevicePathAt(i, &device)) || !device) continue;
            RECT bounds{};
            const bool match = shell->GetMonitorRECT(device, &bounds) == S_OK && EqualRect(&monitor, &bounds);
            const auto result = match ? Path(shell.Get(), device, selected) : E_FAIL;
            CoTaskMemFree(device);
            // An explicitly empty wallpaper means solid color, not a missing file.
            if (result == S_OK && (selected.empty() || Decode(selected, background, image))) return image;
            if (match) break;
        }
        std::wstring common;
        if (Path(shell.Get(), nullptr, common) == S_OK) {
            if (common.empty() && selected.empty()) return image;
            shared = selected.empty() || common == selected;
            if (selected.empty() && Decode(common, background, image)) return image;
        }
    }
    // SPI and TranscodedWallpaper are global. A failed secondary display
    // lookup must not silently show the primary display's unrelated picture.
    if (!shared && mode != DWPOS_SPAN) return image;
    wchar_t path[32768]{};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, ARRAYSIZE(path), path, 0)) {
        if (!*path && selected.empty()) return image;
        if (selected != path && Decode(path, background, image)) return image;
    }
    const auto length = GetEnvironmentVariableW(L"APPDATA", path, ARRAYSIZE(path));
    if (length && length < ARRAYSIZE(path))
        Decode(std::wstring(path) + L"\\Microsoft\\Windows\\Themes\\TranscodedWallpaper", background, image);
    return image;
}
} // namespace wallpaper_pixels

// The material worker already owns its COM apartment and per-monitor DPI context.
inline WallpaperPixels LoadWallpaperPixels(RECT monitor, RECT desktop,
                                           const std::wstring& still = {}, bool cover = true) {
    auto mode = DWPOS_FILL;
    auto background = wallpaper_pixels::Opaque(GetSysColor(COLOR_BACKGROUND));
    if (IsRectEmpty(&monitor)) return {};
    try {
        wallpaper_pixels::Image image;
        if (!still.empty() && wallpaper_pixels::Decode(still, background, image))
            mode = cover ? DWPOS_FILL : DWPOS_FIT;
        else
            image = wallpaper_pixels::Read(monitor, desktop, mode, background);
        return wallpaper_pixels::Project(monitor, desktop, mode, background, image);
    } catch (...) {
        return {1, 1, {background}};
    }
}
} // namespace lume_glass
