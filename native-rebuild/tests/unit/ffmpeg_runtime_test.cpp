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

struct Module {
    const wchar_t* wide;
    const char* name;
};

void PrintImportTable(const char* label, DWORD rva, bool isDelay) {
    const auto* base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    if (!rva) {
        std::cout << label << ": none\n";
        return;
    }
    const auto* directory = reinterpret_cast<const IMAGE_DATA_DIRECTORY*>(base + rva);
    if (!isDelay) {
        for (const auto* entry = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(directory);
             entry->Name != 0; ++entry) {
            std::cout << label << ": " << reinterpret_cast<const char*>(base + entry->Name) << "\n";
        }
        return;
    }
    struct DelayDescriptor {
        DWORD attributes;
        DWORD nameRva;
        DWORD module;
        DWORD iat;
        DWORD intTable;
        DWORD boundIat;
        DWORD unloadIat;
        DWORD timestamp;
    };
    for (const auto* entry = reinterpret_cast<const DelayDescriptor*>(directory);
         entry->nameRva != 0; ++entry) {
        std::cout << label << ": " << reinterpret_cast<const char*>(base + entry->nameRva) << "\n";
    }
}

constexpr Module kModules[] = {
    {L"avcodec-63.dll", "avcodec-63.dll"},
    {L"avformat-63.dll", "avformat-63.dll"},
    {L"avutil-61.dll", "avutil-61.dll"},
    {L"swscale-10.dll", "swscale-10.dll"},
    {L"swresample-7.dll", "swresample-7.dll"},
};

void VerifyMapped(bool mapped) {
    std::string mismatch;
    for (const auto& module : kModules) {
        const bool loaded = GetModuleHandleW(module.wide) != nullptr;
        if (loaded != mapped) {
            if (!mismatch.empty()) mismatch += ", ";
            mismatch += module.name;
        }
    }
    if (!mismatch.empty()) {
        throw std::runtime_error(mapped
            ? "FFmpeg module was not loaded: " + mismatch
            : "FFmpeg module was still loaded after unload: " + mismatch);
    }
}
}

int main() {
    try {
        std::cout << "stage: initial\n";
        {
            const auto* base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
            PrintImportTable("static import",
                nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress, false);
            PrintImportTable("delay import",
                nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress, true);
        }
        Check(!FfmpegRuntimeLoaded(), "FFmpeg should stay unloaded until video playback");
        std::cout << "stage: load\n";
        Check(LoadFfmpegRuntime(), "FFmpeg libraries failed to load");
        VerifyMapped(true);
        std::cout << "stage: unload\n";
        Check(UnloadFfmpegRuntime(), "FFmpeg libraries failed to unload");
        VerifyMapped(false);

        // A second playback session must be able to load the same modules again.
        std::cout << "stage: reload\n";
        Check(LoadFfmpegRuntime(), "FFmpeg libraries failed to reload");
        VerifyMapped(true);
        std::cout << "stage: unload again\n";
        Check(UnloadFfmpegRuntime(), "FFmpeg libraries failed to unload after reload");
        VerifyMapped(false);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "FFmpeg runtime loads on demand and unloads completely\n";
    return 0;
}
