#pragma once

#include "core/wallpaper/mpv_controller.h"
#include "platform/windows/mpv_process_controller.h"
#include "platform/windows/wallpaper/static_image.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lume::platform::windows {

// Owns video wallpaper decoding and presentation inside IceShell.
// FFmpeg decodes into D3D11 textures; the controller presents them through a
// DXGI swap chain in its own desktop-attached host window. Static images keep
// using the native GDI host. The executable argument is accepted for source
// compatibility with the previous mpv launcher and is ignored.
class FfmpegWallpaperController final : public lume::wallpaper::IMpvController {
public:
    explicit FfmpegWallpaperController(std::wstring executable, HWND verificationParent = nullptr);
    ~FfmpegWallpaperController() override;
    FfmpegWallpaperController(const FfmpegWallpaperController&) = delete;
    FfmpegWallpaperController& operator=(const FfmpegWallpaperController&) = delete;

    bool Start(std::uint64_t displayId, const std::string& mediaPath) override;
    bool StartWithFade(std::uint64_t displayId, const std::string& mediaPath, int durationMs);
    bool AdvanceFades(ULONGLONG now);
    DWORD FadeDuration(std::uint64_t displayId) const;
    bool Command(std::uint64_t displayId, lume::wallpaper::MpvCommand command) override;
    void Stop(std::uint64_t displayId) override;
    bool Recover(std::uint64_t displayId) override;

    bool IsRunning(std::uint64_t displayId) const;
    std::uint64_t PrivateBytes(std::uint64_t displayId) const;
    std::optional<MpvPlayerIdentity> PlayerIdentity(std::uint64_t displayId) const;
    std::optional<unsigned long> ExitCode(std::uint64_t displayId) const;
    bool SaveFrame(std::uint64_t displayId, const std::wstring& path);
    std::string LastError() const;
    bool SetVolume(std::uint64_t displayId, int volume);
    bool SetFit(std::uint64_t displayId, bool cover);
    bool SetBalancedMode(bool enabled);
    bool AllowMediaUrlPrefix(const std::string& trustedPrefix);
    void RevokeMediaUrlPrefix(const std::string& trustedPrefix);
    bool AllowStaticImageSource(const std::string& url, wallpaper::StaticImageSource source);
    std::vector<std::uint64_t> ActiveDisplays() const;
    bool EnsureAttached(std::uint64_t displayId);
    bool EnsurePlayback(std::uint64_t displayId, bool paused);
    std::string PlaybackDiagnostics(std::uint64_t displayId);
    void SetCancellation(const std::atomic<bool>* cancellation);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace lume::platform::windows
