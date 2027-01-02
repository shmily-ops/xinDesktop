#include "platform/windows/wallpaper/ffmpeg_video_player.h"

#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace lume::platform::windows::wallpaper;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

constexpr const wchar_t* kModules[] = {
    L"avcodec-63.dll", L"avformat-63.dll", L"avutil-61.dll", L"swscale-10.dll", L"swresample-7.dll"
};

void VerifyMapped(bool mapped) {
    for (const auto* name : kModules) {
        const bool loaded = GetModuleHandleW(name) != nullptr;
        if (loaded != mapped) {
            throw std::runtime_error(mapped
                ? "FFmpeg module was not loaded"
                : "FFmpeg module was still loaded after unload");
        }
    }
}
}

int main() {
    try {
        Check(!FfmpegRuntimeLoaded(), "FFmpeg should stay unloaded until video playback");
        Check(LoadFfmpegRuntime(), "FFmpeg libraries failed to load");
        VerifyMapped(true);
        Check(UnloadFfmpegRuntime(), "FFmpeg libraries failed to unload");
        VerifyMapped(false);

        // A second playback session must be able to load the same modules again.
        Check(LoadFfmpegRuntime(), "FFmpeg libraries failed to reload");
        VerifyMapped(true);
        Check(UnloadFfmpegRuntime(), "FFmpeg libraries failed to unload after reload");
        VerifyMapped(false);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "FFmpeg runtime loads on demand and unloads completely\n";
    return 0;
}
