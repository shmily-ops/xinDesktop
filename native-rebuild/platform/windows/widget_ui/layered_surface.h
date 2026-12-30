#pragma once

#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/layered_surface_diff.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace lume::platform::windows {

// Shared transparent-surface presenter for native overlays. It is deliberately
// independent of Dock state or layout so other desktop surfaces can reuse it.
class LayeredSurface final {
public:
    LayeredSurface() = default;
    LayeredSurface(const LayeredSurface&) = delete;
    LayeredSurface& operator=(const LayeredSurface&) = delete;
    ~LayeredSurface() { Release(); }
    // Direct2D DC targets can paint straight into the same top-down BGRA DIB.
    // Both handles are borrowed until the next resize or Release().
    HDC Dc() const { return dc_; }
    UINT32* Pixels() const { return static_cast<UINT32*>(pixels_); }
    bool EnsureSize(unsigned width, unsigned height) {
        if (!dc_ || width_ != width || height_ != height) {
            Release();
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = static_cast<LONG>(width);
            info.bmiHeader.biHeight = -static_cast<LONG>(height);
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            dc_ = CreateCompatibleDC(nullptr);
            dib_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels_, nullptr, 0);
            if (!dc_ || !dib_ || !pixels_) { Release(); return false; }
            original_ = SelectObject(dc_, dib_);
            if (!original_) { Release(); return false; }
            width_ = width;
            height_ = height;
            fresh_ = true;
        }
        return true;
    }
    // Copies a full top-down BGRA frame and records the exact changed pixel
    // bounds against the previous frame still resident in the DIB.
    bool ReplacePixels(const void* source, UINT sourceStrideBytes) {
        if (!source || !pixels_ || sourceStrideBytes < width_ * 4) return false;
        return WriteRegion(static_cast<const BYTE*>(source), sourceStrideBytes, width_, height_);
    }
    // Direct writes through Pixels()/Dc() are opaque to the diff tracker.
    // Forces the next PresentFrame() to upload the complete surface.
    void Invalidate() {
        diffTracked_ = false;
        hasDirty_ = false;
        dirty_ = {};
    }
    bool Upload(const WidgetBitmap& bitmap) {
        return Upload(bitmap,bitmap.width,bitmap.height);
    }
    bool Upload(const WidgetBitmap& bitmap,unsigned liveWidth,unsigned liveHeight) {
        if (!EnsureSize(bitmap.width, bitmap.height)) return false;
        liveWidth=std::min(liveWidth,bitmap.width);liveHeight=std::min(liveHeight,bitmap.height);
        if (!liveWidth || !liveHeight) return true;
        if (bitmap.pixels.empty()) return false;
        return WriteRegion(reinterpret_cast<const BYTE*>(bitmap.pixels.data()),
                           bitmap.width * 4, liveWidth, liveHeight);
    }
    bool Compose(HWND window, POINT position, SIZE size, POINT source = {}, BYTE opacity = 255) {
        if (!dc_) return false;
        size.cx = std::clamp(size.cx, 1L, static_cast<LONG>(width_) - source.x);
        size.cy = std::clamp(size.cy, 1L, static_cast<LONG>(height_) - source.y);
        BLENDFUNCTION blend{AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
        const bool ok = UpdateLayeredWindow(window, nullptr, &position, &size, dc_, &source, 0,
                                            &blend, ULW_ALPHA) != FALSE;
        // Compose can present a sub-rectangle and may target any window; the
        // next PresentFrame must establish a full baseline for this window.
        presented_ = false;
        diffTracked_ = false;
        hasDirty_ = false;
        dirty_ = {};
        if (ok) fresh_ = false;
        return ok;
    }
    bool Present(HWND window, const WidgetBitmap& bitmap, const POINT* position = nullptr,
                 BYTE opacity = 255) {
        if (!Upload(bitmap)) return false;
        return PresentFrame(window, position, opacity);
    }
    bool PresentFrame(HWND window, const POINT* position = nullptr, BYTE opacity = 255) {
        if (!dc_) return false;
        SIZE size{static_cast<LONG>(width_), static_cast<LONG>(height_)};
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
        POINT destination = position ? *position : POINT{};
        const bool sameTarget = presented_ && presentedWindow_ == window &&
            presentedWidth_ == width_ && presentedHeight_ == height_ &&
            presentedOpacity_ == opacity &&
            (!position || (presentedHasPosition_ &&
                           presentedPosition_.x == position->x &&
                           presentedPosition_.y == position->y));
        if (diffTracked_ && !fresh_ && sameTarget) {
            if (!hasDirty_) {
                // Identical frame: keep the existing layered content. When a
                // destination was requested, verify the window is still there
                // at that geometry so an external move is not silently ignored.
                RECT actual{};
                if (!position || (GetWindowRect(window, &actual) &&
                                  actual.left == position->x && actual.top == position->y &&
                                  actual.right - actual.left == static_cast<LONG>(width_) &&
                                  actual.bottom - actual.top == static_cast<LONG>(height_)))
                    return true;
            }
            const RECT dirty = dirty_;
            const bool partial = !(dirty.left <= 0 && dirty.top <= 0 &&
                                   dirty.right >= static_cast<LONG>(width_) &&
                                   dirty.bottom >= static_cast<LONG>(height_));
            if (partial && dirty.left < dirty.right && dirty.top < dirty.bottom) {
                UPDATELAYEREDWINDOWINFO info{};
                info.cbSize = sizeof(info);
                info.pptDst = position ? &destination : nullptr;
                info.psize = &size;
                info.hdcSrc = dc_;
                info.pptSrc = &source;
                info.pblend = &blend;
                info.dwFlags = ULW_ALPHA;
                info.prcDirty = &dirty;
                if (UpdateLayeredWindowIndirect(window, &info) != FALSE) {
                    RecordPresented(window, position, opacity);
                    return true;
                }
                // Unsupported or invalid dirty update: fall back to a full
                // upload so no stale pixels can remain on screen.
            }
        }
        const BOOL ok = UpdateLayeredWindow(window, nullptr, position ? &destination : nullptr,
                                            &size, dc_, &source, 0, &blend, ULW_ALPHA);
        if (!ok) return false;
        RecordPresented(window, position, opacity);
        fresh_ = false;
        return true;
    }
    unsigned Width() const { return width_; }
    unsigned Height() const { return height_; }
    void Release() {
        if (dc_) {
            if (original_) SelectObject(dc_, original_);
            DeleteDC(dc_);
        }
        if (dib_) DeleteObject(dib_);
        dc_ = nullptr; dib_ = nullptr; original_ = nullptr; pixels_ = nullptr;
        width_ = height_ = 0;
        fresh_ = true;
        diffTracked_ = false;
        hasDirty_ = false;
        dirty_ = {};
        presented_ = false;
        presentedWindow_ = nullptr;
        presentedHasPosition_ = false;
        presentedPosition_ = {};
        presentedOpacity_ = 255;
        presentedWidth_ = presentedHeight_ = 0;
    }
private:
    bool WriteRegion(const BYTE* source, UINT sourceStrideBytes,
                     unsigned copyWidth, unsigned copyHeight) {
        if (!pixels_ || !source || !width_ || !height_) return false;
        copyWidth = std::min(copyWidth, width_);
        copyHeight = std::min(copyHeight, height_);
        if (!copyWidth || !copyHeight) return true;
        auto* destination = static_cast<BYTE*>(pixels_);
        const std::size_t destinationStride = static_cast<std::size_t>(width_) * 4;
        if (fresh_) {
            dirty_ = {0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
            hasDirty_ = true;
            diffTracked_ = true;
            fresh_ = false;
        } else if (!diffTracked_) {
            dirty_ = {};
            hasDirty_ = false;
            diffTracked_ = true;
            PixelDirtyBounds bounds{};
            for (unsigned y = 0; y < copyHeight; ++y) {
                const auto* previousRow = reinterpret_cast<const std::uint32_t*>(
                    destination + static_cast<std::size_t>(y) * destinationStride);
                const auto* nextRow = reinterpret_cast<const std::uint32_t*>(
                    source + static_cast<std::size_t>(y) * sourceStrideBytes);
                AccumulateDirtyRow(bounds, previousRow, nextRow, copyWidth, y);
                std::memcpy(destination + static_cast<std::size_t>(y) * destinationStride,
                            source + static_cast<std::size_t>(y) * sourceStrideBytes,
                            static_cast<std::size_t>(copyWidth) * 4);
            }
            if (!bounds.Empty()) {
                dirty_ = {static_cast<LONG>(bounds.left), static_cast<LONG>(bounds.top),
                          static_cast<LONG>(bounds.right), static_cast<LONG>(bounds.bottom)};
                hasDirty_ = true;
            }
            return true;
        }
        PixelDirtyBounds bounds{};
        for (unsigned y = 0; y < copyHeight; ++y) {
            const auto* previousRow = reinterpret_cast<const std::uint32_t*>(
                destination + static_cast<std::size_t>(y) * destinationStride);
            const auto* nextRow = reinterpret_cast<const std::uint32_t*>(
                source + static_cast<std::size_t>(y) * sourceStrideBytes);
            AccumulateDirtyRow(bounds, previousRow, nextRow, copyWidth, y);
            std::memcpy(destination + static_cast<std::size_t>(y) * destinationStride,
                        source + static_cast<std::size_t>(y) * sourceStrideBytes,
                        static_cast<std::size_t>(copyWidth) * 4);
        }
        if (bounds.Empty()) return true;
        const RECT changed{static_cast<LONG>(bounds.left), static_cast<LONG>(bounds.top),
                           static_cast<LONG>(bounds.right), static_cast<LONG>(bounds.bottom)};
        if (!hasDirty_) {
            dirty_ = changed;
            hasDirty_ = true;
        } else {
            dirty_.left = std::min(dirty_.left, changed.left);
            dirty_.top = std::min(dirty_.top, changed.top);
            dirty_.right = std::max(dirty_.right, changed.right);
            dirty_.bottom = std::max(dirty_.bottom, changed.bottom);
        }
        return true;
    }
    void RecordPresented(HWND window, const POINT* position, BYTE opacity) {
        presented_ = true;
        presentedWindow_ = window;
        presentedOpacity_ = opacity;
        presentedWidth_ = width_;
        presentedHeight_ = height_;
        if (position) {
            presentedHasPosition_ = true;
            presentedPosition_ = *position;
        }
        diffTracked_ = false;
        hasDirty_ = false;
        dirty_ = {};
    }
    HDC dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ original_ = nullptr;
    void* pixels_ = nullptr;
    unsigned width_ = 0;
    unsigned height_ = 0;
    bool fresh_ = true;
    bool diffTracked_ = false;
    bool hasDirty_ = false;
    RECT dirty_{};
    bool presented_ = false;
    HWND presentedWindow_ = nullptr;
    bool presentedHasPosition_ = false;
    POINT presentedPosition_{};
    BYTE presentedOpacity_ = 255;
    unsigned presentedWidth_ = 0;
    unsigned presentedHeight_ = 0;
};

inline void SubmitMaterial(WidgetMaterialRuntime& material,
                           const LumeMaterialParameters& parameters,
                           LumeMaterialParameters& last) {
    if (material.State() == WidgetMaterialState::Detached) {
        material.Attach(parameters);
        last = parameters;
        return;
    }
    if (std::memcmp(&parameters, &last, sizeof(parameters)) == 0) return;
    material.Update(parameters);
    last = parameters;
}

inline void MaterialContact(HWND window, float width, float height, unsigned dpi,
                            float& x, float& y) {
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(window, &cursor);
    const float px = static_cast<float>(cursor.x) * 96 / dpi;
    const float py = static_cast<float>(cursor.y) * 96 / dpi;
    if (px < 0 || py < 0 || px >= width || py >= height) {
        x = -.62f; y = -.85f; return;
    }
    x = px / (width > 1 ? width : 1) * 2 - 1;
    y = py / (height > 1 ? height : 1) * 2 - 1;
}

}  // namespace lume::platform::windows
