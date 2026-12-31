#pragma once

#include "apps/settings-shell/wallpaper/legacy_library.h"
#include "apps/shell/wallpaper_session.h"
#include "core/wallpaper/weather_effect.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lume::remake {

using WallpaperItem = shell::NativeWallpaperItem;

struct WallpaperDisplay {
    std::uint64_t id = 0;
    std::wstring name;
    int width = 0, height = 0;
    bool primary = false;
    std::string wallpaperId, state, error;
    bool autoPaused = false;
};

struct WallpaperState {
    std::vector<WallpaperItem> items;
    std::vector<WallpaperDisplay> displays;
    std::string error, catalogError, status, downloading, downloadThumbnail;
    bool loading = false, busy = false, playerAvailable = false;
    bool hasImages = false, hasVideos = false;
    bool moreImages = false, moreVideos = false;
    unsigned selectedTopic = 0, indexedTopic = 0;
    std::uint64_t itemsVersion = 0;
    std::uint64_t received = 0, total = 0;
    std::vector<std::string> queued;
    bool panelIndexed = false, panelMore = false;
    unsigned panelTab = 0, panelSeed = 0;
    bool hasFeatured = false, featuredLoading = false;
    std::string featuredError;
};

// UI thread only except SetPerformanceSettings. "changed" posts a message to the shell; do not destroy
// the active session synchronously inside its notification callback.
class WallpaperController final {
public:
    using PerformanceSettings = application_settings::Preferences::PerformanceSettings;
    explicit WallpaperController(shell::WallpaperSessionOptions::NativeCatalogFixture fixture = {},
        std::function<wallpaper::CatalogResult(const std::atomic<bool>&)> featuredFixture = {});
    ~WallpaperController();
    WallpaperController(const WallpaperController&) = delete;
    WallpaperController& operator=(const WallpaperController&) = delete;

    bool Initialize(HINSTANCE instance, HWND owner, std::string root,
        std::function<void()> changed, PerformanceSettings performance = {}, LegacyWallpaperPaths legacy = {});
    bool Open(bool mine = true, bool needImages = false);
    void Close();
    // The top-bar panel and the settings gallery independently keep the same
    // catalog alive. Opening the panel only requests the static collection.
    bool OpenPanel(unsigned tab = 0, unsigned seed = 0, std::size_t count = 0);
    void SetPanelFeed(unsigned tab, unsigned seed, std::size_t count);
    void ClosePanel();
    void ReleaseIdle();
    void Shutdown();
    bool HasWork() const;
    // Application-settings worker. A dormant gallery only remembers the
    // policy for its next player session, without creating the session.
    bool SetPerformanceSettings(const PerformanceSettings& settings);
    const WallpaperState& State() const;
    // false requests the video list; true requests static images only.
    bool EnsureCatalog(bool needImages);
    bool Refresh(bool needImages = false);
    bool EnsureFeatured(bool force = false);
    bool LoadMore(bool images);
    void SelectTopic(unsigned topic);
    bool Import();
    bool Import(std::vector<std::wstring> paths);
    bool ToggleFavorite(const std::string& id);
    bool PreviewVideo(const std::string& id,
        std::function<void(std::wstring,shell::WallpaperSession::PreviewStream)> play);
    void DismissDownloadError();
    bool Download(const std::string& id);
    bool Cancel(const std::string& id);
    bool Remove(const std::string& id);
    // Display 0 means all connected displays.
    bool Apply(const std::string& id, std::uint64_t display = 0);
    bool Stop(std::uint64_t display = 0);
    bool Pause(std::uint64_t display, bool paused);

    // Overlay weather particles rendered above the active desktop wallpaper.
    // Persisted next to the wallpaper library; independent of the mpv player.
    wallpaper::WeatherEffectSettings WeatherEffect() const;
    bool SetWeatherEffect(const wallpaper::WeatherEffectSettings& settings);

private:
    friend class WallpaperPlaylist;
    // A brief local-only projection for a tick is independent of either UI.
    bool BeginPlaylistRead();
    void EndPlaylistRead();
    bool ApplyForPlaylist(const std::string& id, std::uint64_t display, int durationMs);
    std::uint64_t PlaybackRevision() const;
    bool PlaylistStopped() const;
    void ResumePlaylist();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lume::remake
