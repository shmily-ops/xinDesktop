#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace lume::platform::windows::wallpaper {

// Forces the delay-loaded FFmpeg runtime to load and checks every library is
// callable. Normal playback loads the libraries on first use.
bool LoadFfmpegRuntime();
// Unloads the delay-loaded FFmpeg DLLs after every video player has stopped.
// Returns true only when none of the five modules remain mapped.
bool UnloadFfmpegRuntime();
bool FfmpegRuntimeLoaded();

// Native video wallpaper renderer. FFmpeg (libavformat/libavcodec) decodes
// directly into D3D11 textures and IceShell presents the frame itself through
// a DXGI swap chain owned by this player. One instance renders one display.
class FfmpegVideoPlayer {
public:
    FfmpegVideoPlayer();
    ~FfmpegVideoPlayer();
    FfmpegVideoPlayer(const FfmpegVideoPlayer&) = delete;
    FfmpegVideoPlayer& operator=(const FfmpegVideoPlayer&) = delete;

    // Starts decoding on a worker thread and waits until the first frame has
    // been presented (or fails). `host` must outlive the player.
    bool Start(HWND host, const std::string& media, int width, int height,
        bool cover, bool paused, std::string& error);
    void Stop();

    bool Running() const;
    void SetPaused(bool paused);
    void SetCover(bool cover);
    void Resize(int width, int height);
    // Captures the current frame as a BGRA still for the sign-in backdrop.
    bool SaveFrame(const std::wstring& path);
    std::uint64_t PresentedFrames() const;
    std::uint64_t LastPresentTick() const;
    std::string FailedError() const;
    std::string Diagnostics() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace lume::platform::windows::wallpaper
