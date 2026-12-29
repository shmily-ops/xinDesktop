#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace lume::remake {
class WallpaperController;

struct WallpaperPlaylistSettings {
    std::vector<std::string> ids;
    int mode = 0; // 0: timer, 1: on startup, 2: manual
    int intervalSeconds = 5 * 60;
    bool random = true;
    bool fade = true;
    int durationMs = 1500;
};

// Owned by the settings shell. The UI thread owns both the timer and the
// playlist; playback continues on the existing wallpaper actor.
class WallpaperPlaylist final {
public:
    explicit WallpaperPlaylist(WallpaperController& controller) : controller_(controller) {}
    ~WallpaperPlaylist() { Shutdown(); }
    WallpaperPlaylist(const WallpaperPlaylist&) = delete;
    WallpaperPlaylist& operator=(const WallpaperPlaylist&) = delete;

    static constexpr UINT_PTR Timer = 0x7475;
    void Initialize(HWND owner, const std::string& wallpaperRoot);
    void Shutdown();
    void DataChanged();
    void Tick();
    bool PlayNext();
    const WallpaperPlaylistSettings& Get() const { return settings_; }
    bool Save(WallpaperPlaylistSettings next);
    bool Contains(const std::string& id) const;
    bool Toggle(const std::string& id);

private:
    void Schedule();
    void EndRead();
    bool Advance();
    bool StartRead(bool manual);
    WallpaperController& controller_;
    WallpaperPlaylistSettings settings_;
    std::string path_;
    HWND owner_ = nullptr;
    ULONGLONG due_ = 0;
    std::uint64_t revision_ = 0;
    bool writable_ = false, pending_ = false, manual_ = false;
};
}
