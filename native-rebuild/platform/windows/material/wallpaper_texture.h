#pragma once
#include "wallpaper_pixels.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <vector>

namespace lume_glass {
// One cache per Graphics device. Only live material instances own textures.
class WallpaperCache {
    struct Still {
        RECT monitor;
        std::wstring path;
        bool cover;
        DWORD fadeMs;
        std::chrono::steady_clock::time_point published = std::chrono::steady_clock::now();
        std::atomic<bool> retired{false};
        Still(RECT bounds, const wchar_t* file, bool fill, DWORD fade)
            : monitor(bounds), path(file), cover(fill), fadeMs(fade) {}
    };
    inline static std::mutex sourcesMutex_;
    inline static std::vector<std::shared_ptr<Still>> sources_;
    inline static std::atomic<ULONGLONG> systemRevision_{0}, refreshAt_{0};

    static ULONGLONG SystemRevision() {
        auto due = refreshAt_.load();
        if (due && GetTickCount64() >= due && refreshAt_.compare_exchange_strong(due, 0))
            ++systemRevision_;
        return systemRevision_.load();
    }

public:
    struct Frame {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        float FadeProgress() const {
            if (!still || !still->fadeMs) return 1.f;
            const auto elapsed = std::chrono::steady_clock::now() - still->published;
            return (std::min)(1.f, std::chrono::duration<float, std::milli>(elapsed).count() / still->fadeMs);
        }

    private:
        friend class WallpaperCache;
        std::once_flag load;
        const WallpaperCache* cache = nullptr;
        ID3D11Device* device = nullptr; // Identity only; the view retains its device.
        RECT monitor{}, desktop{};
        ULONGLONG generation = 0;
        std::shared_ptr<Still> still;
    };

    static void Invalidate() {
        // Let Explorer finish the last change in a burst, not just the first.
        // The existing render wait handles the deadline without a new timer.
        refreshAt_ = GetTickCount64() + 150;
    }

    static bool SetWallpaper(const RECT* monitor, const wchar_t* path, bool cover, DWORD fadeMs = 0) {
        std::lock_guard<std::mutex> lock(sourcesMutex_);
        bool removed = false;
        for (auto it = sources_.begin(); it != sources_.end();) {
            const auto& source = *it;
            if (monitor && !EqualRect(&source->monitor, monitor)) { ++it; continue; }
            if (path && source->path == path && source->cover == cover) return false;
            source->retired = true;
            removed = true;
            it = sources_.erase(it);
        }
        if (path) sources_.push_back(std::make_shared<Still>(*monitor, path, cover, fadeMs));
        // Glass may have first attached after playback started, with a
        // Windows texture and no registered still. Refresh that case on stop too.
        if (!removed) ++systemRevision_;
        return true;
    }

    bool Current(const std::shared_ptr<Frame>& frame, RECT monitor, RECT desktop) const {
        return frame && frame->view && frame->cache == this &&
            (frame->still ? !frame->still->retired.load() : frame->generation == SystemRevision()) &&
            EqualRect(&frame->monitor, &monitor) && EqualRect(&frame->desktop, &desktop);
    }

    // Call without the immediate-context lock. Publish the pending frame
    // first so concurrent requests share one decode, even before upload.
    std::shared_ptr<Frame> Acquire(ID3D11Device* device, RECT monitor, RECT desktop) {
        if (!device || IsRectEmpty(&monitor)) return {};
        std::shared_ptr<Frame> frame;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::lock_guard<std::mutex> sourcesLock(sourcesMutex_);
            const auto revision = SystemRevision();
            std::shared_ptr<Still> still;
            for (const auto& source : sources_)
                if (EqualRect(&source->monitor, &monitor)) { still = source; break; }
            for (auto it = frames_.begin(); it != frames_.end();) {
                auto candidate = it->lock();
                if (!candidate || (candidate->still ? candidate->still->retired.load() : candidate->generation != revision)) {
                    it = frames_.erase(it);
                    continue;
                }
                if (candidate->device == device && EqualRect(&candidate->monitor, &monitor) &&
                    EqualRect(&candidate->desktop, &desktop)) frame = std::move(candidate);
                ++it;
            }
            if (!frame) {
                frame = std::make_shared<Frame>();
                frame->cache = this;
                frame->device = device;
                frame->monitor = monitor;
                frame->desktop = desktop;
                frame->generation = revision;
                frame->still = std::move(still);
                frames_.push_back(frame);
            }
        }
        // Other monitors can load in parallel. No CPU bitmap survives this call.
        std::call_once(frame->load, [&] {
            const auto& source = frame->still;
            const auto pixels = source ? LoadWallpaperPixels(monitor, desktop, source->path, source->cover)
                                       : LoadWallpaperPixels(monitor, desktop);
            if (pixels.bgra.empty()) return;
            D3D11_TEXTURE2D_DESC description{};
            description.Width = pixels.width;
            description.Height = pixels.height;
            description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
            description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            description.Usage = D3D11_USAGE_IMMUTABLE;
            description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const D3D11_SUBRESOURCE_DATA data{pixels.bgra.data(), pixels.width * 4u, 0};
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            if (SUCCEEDED(device->CreateTexture2D(&description, &data, &texture)))
                device->CreateShaderResourceView(texture.Get(), nullptr, frame->view.GetAddressOf());
        });
        return frame->view ? frame : nullptr;
    }

private:
    std::mutex mutex_;
    std::vector<std::weak_ptr<Frame>> frames_;
};
} // namespace lume_glass
