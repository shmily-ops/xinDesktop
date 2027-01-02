#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "apps/settings-shell/wallpaper/wallpaper_topics.h"

#include "core/wallpaper/favorites.h"
#include "core/wallpaper/playback_preferences.h"
#include "core/wallpaper/weather_effect.h"
#include "core/wallpaper/default_profile.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/text_util.h"
#include "platform/windows/wallpaper/weather_effect_renderer.h"
#include "vendor/nlohmann/json.hpp"
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace lume::remake {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Action = ui::WallpaperAction;
std::wstring PlayerPath(HINSTANCE instance) {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(instance, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) return {};
    path.resize(size);
    return (fs::path(path).parent_path() / L"wallpaper-runtime" / L"mpv.exe").wstring();
}

WallpaperDisplay ReadDisplay(const Json& record) {
    WallpaperDisplay display;
    const auto& id = record.at("id").get_ref<const std::string&>();
    const auto parsed = std::from_chars(id.data(), id.data() + id.size(), display.id);
    if (parsed.ec != std::errc{} || parsed.ptr != id.data() + id.size()) return {};
    display.name = text::Wide(record.at("name").get_ref<const std::string&>());
    display.width = record.value("width", 0);
    display.height = record.value("height", 0);
    display.primary = record.value("primary", false);
    display.wallpaperId = record.value("wallpaperId", std::string{});
    display.state = record.value("state", std::string{});
    display.error = record.value("error", std::string{});
    display.autoPaused = record.value("autoPaused", false);
    return display;
}
} // namespace

std::optional<fs::path> LegacyWallpaperPaths::Preferred(const fs::path& settings) noexcept {
    try {
        if (!settings.is_absolute()) return fs::path{};
        for (const auto* name : {L"application-settings.json", L"application-settings.json.bak"}) {
            const auto config = settings / name;
            if (!fs::exists(config)) continue;
            std::string bytes;
            if (!platform::windows::LocalSettingsFileStore{}.ReadBounded(config.u8string(), 65536, bytes))
                return std::nullopt;
            const auto decoded = application_settings::DecodePreferences(bytes);
            if (!decoded.error.empty()) continue;
            // A valid reset to the default must supersede an older choice.
            const auto chosen = fs::u8path(decoded.preferences.wallpaperDirectory);
            return chosen.is_absolute() ? chosen : fs::path{};
        }
        return fs::path{};
    } catch (...) { return std::nullopt; }
}

std::optional<std::string> LegacyWallpaperPaths::Find(const fs::path& current) const noexcept {
    try {
        if (settingsUnavailable) return std::nullopt;
        // GetWallpaperRootPathFor also creates, moves and tests writes to the
        // old folders. Only look for existing manifests, in original shell order.
        const auto preferred = Preferred(settings);
        if (!preferred) return std::nullopt;
        const auto& chosen = *preferred;
        // Don't silently switch to an older installation-side library if the
        // configured drive is offline. Reconnecting it should restore the rows.
        if (chosen.is_absolute() && !fs::is_directory(chosen)) return std::nullopt;
        const auto installed = program / L"Wallpapers", historical = localData / L"Wallpapers";
        for (const auto& folder : {chosen, previousProgram / L"Wallpapers", installed, historical}) {
            if (!folder.is_absolute()) continue;
            if (!fs::exists(folder / L"library.json") && !fs::exists(folder / L"library.json.bak")) continue;
            // First-run discovery can precede creation of the new library.
            // equivalent() requires two existing endpoints on Windows.
            if (fs::exists(current) && fs::equivalent(folder, current)) return std::string{};
            return folder.u8string();
        }
        return std::string{};
    } catch (...) { return std::nullopt; }
}

struct WallpaperController::Impl {
    HINSTANCE instance = nullptr;
    HWND owner = nullptr;
    fs::path root;
    LegacyWallpaperPaths legacy;
    shell::WallpaperSessionOptions::NativeCatalogFixture fixture;
    std::function<wallpaper::CatalogResult(const std::atomic<bool>&)> featuredFixture;
    std::function<void()> changed;
    // Serialize policy updates from the settings worker with UI-thread
    // creation and destruction. Session callbacks never take this lock.
    std::mutex policyMutex;
    PerformanceSettings performance;
    platform::windows::LocalSettingsFileStore files;
    wallpaper::LoadedFavorites favorites;
    std::unique_ptr<shell::WallpaperSession> session;
    wallpaper::WeatherEffectSettings weather;
    std::unique_ptr<platform::windows::wallpaper::WeatherEffectOverlay> weatherOverlay;
    WallpaperState state;
    std::uint64_t itemsVersion = 0;
    bool galleryOpen = false, panelOpen = false, choosing = false;
    bool playlistRead = false, playlistStopped = false;
    std::uint64_t playbackRevision = 0;
    bool dismissedDownloadError = false, showingDownloadError = false;

    void Notify() const {
        if (changed) changed();
    }

    bool Fail(const char* code) {
        state.error = code;
        Notify();
        return false;
    }

    std::string FavoritesPath() const { return (root / "favorites.json").u8string(); }
    bool Visible() const { return galleryOpen || panelOpen || playlistRead; }

    bool RequestCatalog(bool, bool) {
        // No remote catalog in the personal build.
        return false;
    }

    void Receive(const std::wstring& message) {
        if (!Visible()) {
            if (session && !session->HasWork()) Notify();
            return;
        }
        try {
            const auto update = Json::parse(text::Utf8(message));
            if (update.at("type") == "wallpaper-state") {
                showingDownloadError = false;
                state.error = update.value("error", std::string{});
                state.status = update.value("catalogStatus", std::string{});
                state.catalogError = update.value("catalogError", std::string{});
                const auto detail = state.catalogError.find(':');
                if (detail != std::string::npos) state.catalogError.resize(detail);
                if (state.catalogError == "WALLPAPER_CATALOG_CACHED") state.catalogError.clear();
                state.loading = state.status == "loading";
                state.hasImages = update.value("hasImages", false);
                state.hasVideos = update.value("hasVideos", false);
                state.moreImages = update.value("moreImages", false);
                state.moreVideos = update.value("moreVideos", false);
                state.selectedTopic = update.value("selectedTopic", 0u);
                state.indexedTopic = update.value("indexedTopic", 0u);
                state.hasFeatured=update.value("hasFeatured",false);
                state.featuredLoading=update.value("featuredLoading",false);
                state.featuredError=update.value("featuredError",std::string{});
                state.panelIndexed = panelOpen && update.value("panelIndexed", false);
                state.panelMore = state.panelIndexed && update.value("panelMore", false);
                state.panelTab = panelOpen ? update.value("panelTab", 0u) : 0u;
                state.panelSeed = panelOpen ? update.value("panelSeed", 0u) : 0u;
                state.busy = update.at("status") == "busy";
                state.playerAvailable = update.value("playerAvailable", false);
                state.queued = update.at("downloadQueue").get<std::vector<std::string>>();
                state.displays.clear();
                for (const auto& record : update.at("displays")) {
                    auto display = ReadDisplay(record);
                    if (display.id) state.displays.push_back(std::move(display));
                }
                if (state.error.empty() && update.at("loadStatus") == "failed")
                    state.error = "WALLPAPER_SAVE_FAILED";
                if (state.error.empty() && !favorites.writable) state.error = "WALLPAPER_FAVORITES_LOAD";
            }
            const auto& download = update.at("download");
            state.downloading = download.at("status") == "running" ?
                download.at("id").get<std::string>() : std::string{};
            state.downloadThumbnail = state.downloading.empty() ? std::string{} :
                download.value("thumbnail",std::string{});
            state.received = download.value("received", std::uint64_t{});
            state.total = download.value("total", std::uint64_t{});
            // Keep a failed transfer visible through any follow-up snapshots
            // until the user's next action or another transfer starts.
            if (download.at("status") != "failed") {
                dismissedDownloadError = false;
            } else {
                const auto& failure = download.at("error").get_ref<const std::string&>();
                if (!dismissedDownloadError && state.error.empty()) {
                    state.error = failure;
                    showingDownloadError = true;
                }
            }
        } catch (...) {
            state.loading = false;
            state.error = "WALLPAPER_RUNTIME_FAILED";
        }
        Notify();
    }

    bool Start() {
        if (session) return true;
        if (root.empty()) return false;
        std::lock_guard lock(policyMutex);
        try {
            shell::WallpaperSessionOptions options;
            options.root = root.u8string();
            options.frameRoot = legacy.frameRoot;
            if (legacy.settingsUnavailable || !legacy.settings.empty() || !legacy.program.empty() || !legacy.localData.empty())
                options.findLegacyLibrary = [paths = legacy, current = root] { return paths.Find(current); };
            options.executable = PlayerPath(instance);
            options.performanceSettings = performance;
            options.verification = static_cast<bool>(fixture);
            options.verificationNativeCatalog = fixture;
            options.verificationFeaturedCatalog = featuredFixture;
            options.nativeTopicIndex = ReadIndexedTopic;
            options.nativePanelIndex = ReadPanelIndex;
            options.nativeItems = [this](std::vector<WallpaperItem> items) {
                if (!Visible()) return;
                for (auto& item : items) {
                    item.favorite = false;
                    if (!item.official) continue;
                    const auto* reviewed = FindReviewedWallpaper(item.id);
                    if (reviewed && reviewed->title) item.title = reviewed->title;
                }
                if (!favorites.ids.empty()) {
                    std::unordered_set<std::string_view> marked(favorites.ids.begin(), favorites.ids.end());
                    for (auto& item : items) item.favorite = marked.count(item.id) != 0;
                }
                state.items = std::move(items);
                state.itemsVersion = ++itemsVersion;
            };
            options.authorizeDownload = [](std::string, std::string,
                                            shell::WallpaperSessionOptions::AdmissionResult completed) {
                completed("WALLPAPER_DOWNLOAD_AUTHORIZATION", {});
            };
            session = std::make_unique<shell::WallpaperSession>(instance, std::move(options),
                [this](const std::wstring& update) { Receive(update); });
            if (session->Restore()) return true;
        } catch (...) {}
        session.reset();
        return false;
    }

    bool Acquire(bool& client, bool loading) {
        if (client) return true;
        if (!Start()) return Fail("WALLPAPER_RUNTIME_FAILED");
        const bool first = !galleryOpen && !panelOpen;
        client = true;
        if (first) {
            state.loading = loading;
            favorites = wallpaper::FavoritesStore(files).Load(FavoritesPath());
            // Local rows are marked in nativeItems; no online favorite metadata is needed.
            session->SetNativePageVisible(true);
        }
        return true;
    }

    void ReleaseProjectionIfUnused() {
        if (Visible()) return;
        session->SetNativePageVisible(false);
        state = {};
        favorites = {};
        dismissedDownloadError = showingDownloadError = false;
        Notify();
    }

    bool Send(Action action, const std::string& id = {}, std::uint64_t display = 0) {
        const bool panelCommand = action == Action::Download || action == Action::CancelDownload ||
            (display && (action == Action::Apply || action == Action::Stop));
        if ((!galleryOpen && !(panelOpen && panelCommand)) || !session || choosing) return false;
        ui::WallpaperPageCommand command;
        command.action = action;
        command.id = id;
        command.display = display;
        if (state.downloading.empty()) dismissedDownloadError = true;
        // The native file picker runs a nested message loop.
        choosing = action == Action::Import;
        const bool submitted = session->HandlePage(command, owner);
        if (submitted) {
            if (action == Action::Apply || action == Action::ApplyAll) {
                ++playbackRevision;
                playlistStopped = false;
            } else if (action == Action::Stop || action == Action::StopAll) {
                ++playbackRevision;
                playlistStopped = !display || std::none_of(state.displays.begin(), state.displays.end(),
                    [display](const auto& other) { return other.id != display && !other.wallpaperId.empty(); });
            } else if (action == Action::Pause || action == Action::Resume || action == Action::Remove) {
                ++playbackRevision;
            }
        }
        choosing = false;
        if (root.empty()) {
            std::lock_guard lock(policyMutex);
            session.reset();
        }
        if (!Visible()) Notify();
        return submitted;
    }
};

WallpaperController::WallpaperController(shell::WallpaperSessionOptions::NativeCatalogFixture fixture,
    std::function<wallpaper::CatalogResult(const std::atomic<bool>&)> featuredFixture)
    : impl_(std::make_unique<Impl>()) {
    impl_->fixture=std::move(fixture);impl_->featuredFixture=std::move(featuredFixture);
}
WallpaperController::~WallpaperController() { Shutdown(); }

bool WallpaperController::Initialize(HINSTANCE instance, HWND owner, std::string root,
        std::function<void()> changed, PerformanceSettings performance, LegacyWallpaperPaths legacy) {
    Shutdown();
    auto& self = *impl_;
    if (self.choosing) return false;
    try {
        const auto directory = fs::u8path(root);
        if (!directory.is_absolute() || root.find('\0') != std::string::npos) return false;
        if (legacy.frameRoot.empty()) legacy.frameRoot = directory / L"frames";
        if (!legacy.frameRoot.is_absolute() || legacy.frameRoot.native().find(L'\0') != std::wstring::npos)
            return false;
        self.instance = instance;
        self.owner = owner;
        self.root = directory;
        self.legacy = std::move(legacy);
        self.changed = std::move(changed);
        {
            std::lock_guard lock(self.policyMutex);
            self.performance = std::move(performance);
        }
        self.weather = {};
        std::string weatherBytes;
        if (self.files.ReadBounded((directory / "weather-effects.json").u8string(), 65536, weatherBytes)) {
            const auto decoded = wallpaper::DecodeWeatherEffectSettings(weatherBytes);
            if (decoded.error.empty()) self.weather = decoded.settings;
        }
        if (self.weather.mode != wallpaper::WeatherEffectMode::Off) {
            self.weatherOverlay = std::make_unique<platform::windows::wallpaper::WeatherEffectOverlay>();
            if (!self.weatherOverlay->Start(self.weather)) self.weatherOverlay.reset();
        }
        // An unused page must not create a worker, media folder, or network
        // request. Only saved playback or unfinished desktop restoration needs it.
        const auto saved = wallpaper::PlaybackPreferencesStore(self.files).Load(
            (directory / "preferences.json").u8string());
        if (!saved.value.displays.empty() ||
            fs::exists(directory / lume::wallpaper::DefaultWallpaperPendingFile)) return self.Start();
        std::error_code ec;
        if (saved.status == "loaded" && fs::file_size(self.legacy.frameRoot / L"frames.json", ec) > 2 && !ec)
            return self.Start();
        return true;
    } catch (...) { return false; }
}

bool WallpaperController::BeginPlaylistRead() {
    auto& self = *impl_;
    if (self.choosing || self.playlistRead || !self.Start()) return false;
    // No catalog or like/favorite lookups for a background tick. Release the
    // transient library vector as soon as the actor has accepted the change.
    if (!self.Visible()) self.session->SetNativePageVisible(true);
    self.playlistRead = true;
    return true;
}

void WallpaperController::EndPlaylistRead() {
    if (!impl_->playlistRead) return;
    impl_->playlistRead = false;
    impl_->ReleaseProjectionIfUnused();
}

bool WallpaperController::ApplyForPlaylist(const std::string& id, std::uint64_t display, int durationMs) {
    return impl_->playlistRead && impl_->session && !impl_->choosing &&
        impl_->session->ApplyForPlaylist(id, display, durationMs);
}

std::uint64_t WallpaperController::PlaybackRevision() const { return impl_->playbackRevision; }
bool WallpaperController::PlaylistStopped() const { return impl_->playlistStopped; }
void WallpaperController::ResumePlaylist() { impl_->playlistStopped = false; }

bool WallpaperController::Open(bool mine, bool needImages) {
    auto& self = *impl_;
    (void)needImages;
    return mine && self.Acquire(self.galleryOpen, false);
}

void WallpaperController::Close() {
    auto& self = *impl_;
    if (!self.galleryOpen) return;
    self.galleryOpen = false;
    self.ReleaseProjectionIfUnused();
}

bool WallpaperController::OpenPanel(unsigned tab, unsigned seed, std::size_t count) {
    auto& self = *impl_;
    if (tab != 2 || !self.Acquire(self.panelOpen, false)) return false;
    // The actor processes commands in order. Let the first cache projection
    // include the requested ranks instead of rebuilding every item twice.
    if (count) SetPanelFeed(tab, seed, count);
    return true;
}

void WallpaperController::SetPanelFeed(unsigned tab, unsigned seed, std::size_t count) {
    if (tab == 2 && impl_->panelOpen && impl_->session) {
        impl_->session->SetNativePanelFeed(tab,seed,count);
    }
}

void WallpaperController::ClosePanel() {
    auto& self = *impl_;
    if (!self.panelOpen) return;
    self.panelOpen = false;
    if (self.galleryOpen || self.playlistRead) self.session->SetNativePanelFeed(0, 0, 0);
    self.ReleaseProjectionIfUnused();
}

void WallpaperController::ReleaseIdle() {
    if (impl_->Visible() || !impl_->session) return;
    std::lock_guard lock(impl_->policyMutex);
    if (!HasWork()) impl_->session.reset();
}

bool WallpaperController::SetPerformanceSettings(const PerformanceSettings& settings) {
    if (!application_settings::IsValidPerformanceSettings(settings)) return false;
    std::lock_guard lock(impl_->policyMutex);
    if (impl_->session && !impl_->session->SetPerformanceSettings(settings)) return false;
    impl_->performance = settings;
    return true;
}

void WallpaperController::Shutdown() {
    impl_->changed = {};
    if (impl_->weatherOverlay) {
        impl_->weatherOverlay->Stop();
        impl_->weatherOverlay.reset();
    }
    impl_->weather = {};
    EndPlaylistRead();
    impl_->playlistStopped = false;
    ClosePanel();
    Close();
    std::lock_guard lock(impl_->policyMutex);
    // Tray exit can run during the file picker's nested message loop.
    // Stop now, but let HandlePage return before destroying its receiver.
    if (impl_->choosing) impl_->session->Shutdown();
    else impl_->session.reset();
    impl_->root.clear();
}

bool WallpaperController::HasWork() const {
    return impl_->choosing || (impl_->session && impl_->session->HasWork());
}

const WallpaperState& WallpaperController::State() const { return impl_->state; }
bool WallpaperController::EnsureCatalog(bool needImages) { return impl_->RequestCatalog(needImages, false); }
bool WallpaperController::Refresh(bool needImages) { return impl_->RequestCatalog(needImages, true); }
bool WallpaperController::EnsureFeatured(bool) { return false; }
void WallpaperController::SelectTopic(unsigned) {}
bool WallpaperController::LoadMore(bool) { return false; }
bool WallpaperController::Import() { return impl_->Send(Action::Import); }

bool WallpaperController::Import(std::vector<std::wstring> paths) {
    if (!impl_->galleryOpen || !impl_->session || impl_->choosing || paths.empty()) return false;
    if (impl_->state.downloading.empty()) impl_->dismissedDownloadError = true;
    impl_->session->HandleDroppedFiles(std::move(paths));
    return true;
}

bool WallpaperController::PreviewVideo(const std::string& id,
        std::function<void(std::wstring,shell::WallpaperSession::PreviewStream)> play) {
    return impl_->galleryOpen && impl_->session && impl_->session->PreviewVideo(id,std::move(play));
}

bool WallpaperController::ToggleFavorite(const std::string& id) {
    auto& self = *impl_;
    if (!self.galleryOpen || !self.session) return false;
    const auto selected = std::find_if(self.state.items.begin(), self.state.items.end(),
        [&](const auto& item) { return item.id == id; });
    if (selected == self.state.items.end()) return self.Fail("WALLPAPER_LIBRARY_NOT_FOUND");
    if (!self.favorites.writable) return self.Fail("WALLPAPER_FAVORITES_LOAD");
    auto ids = self.favorites.ids;
    const auto found = std::find(ids.begin(), ids.end(), id);
    if (found == ids.end()) ids.push_back(id);
    else ids.erase(found);
    if (!wallpaper::FavoritesStore(self.files).Save(self.FavoritesPath(), ids))
        return self.Fail("WALLPAPER_FAVORITES_SAVE");
    self.favorites.ids = std::move(ids);
    selected->favorite = !selected->favorite;
    self.state.itemsVersion = ++self.itemsVersion;
    if (self.state.downloading.empty()) self.dismissedDownloadError = true;
    self.state.error.clear();
    self.Notify();
    return true;
}

void WallpaperController::DismissDownloadError() {
    if (!impl_->showingDownloadError) return;
    impl_->showingDownloadError = false;
    impl_->dismissedDownloadError = true;
    impl_->state.error.clear();
}

bool WallpaperController::Download(const std::string&) { return false; }
bool WallpaperController::Cancel(const std::string& id) { return impl_->Send(Action::CancelDownload, id); }
bool WallpaperController::Remove(const std::string& id) { return impl_->Send(Action::Remove, id); }

bool WallpaperController::Apply(const std::string& id, std::uint64_t display) {
    return impl_->Send(display ? Action::Apply : Action::ApplyAll, id, display);
}

bool WallpaperController::Stop(std::uint64_t display) {
    return impl_->Send(display ? Action::Stop : Action::StopAll, {}, display);
}

bool WallpaperController::Pause(std::uint64_t display, bool paused) {
    const auto action = paused ? Action::Pause : Action::Resume;
    if (display) return impl_->Send(action, {}, display);
    bool sent = false;
    for (const auto& screen : impl_->state.displays)
        if (!screen.wallpaperId.empty() && impl_->Send(action, {}, screen.id)) sent = true;
    return sent;
}

wallpaper::WeatherEffectSettings WallpaperController::WeatherEffect() const {
    return impl_->weather;
}

bool WallpaperController::SetWeatherEffect(const wallpaper::WeatherEffectSettings& settings) {
    auto& self = *impl_;
    if (!wallpaper::ValidWeatherEffectSettings(settings) || self.root.empty()) return false;
    const auto normalized = wallpaper::NormalizeWeatherEffectSettings(settings);
    if (!self.files.Write((self.root / "weather-effects.json").u8string(),
                          wallpaper::EncodeWeatherEffectSettings(normalized))) return false;
    self.weather = normalized;
    if (normalized.mode == wallpaper::WeatherEffectMode::Off) {
        if (self.weatherOverlay) self.weatherOverlay->Stop();
        return true;
    }
    if (!self.weatherOverlay)
        self.weatherOverlay = std::make_unique<platform::windows::wallpaper::WeatherEffectOverlay>();
    if (self.weatherOverlay->Running()) {
        self.weatherOverlay->Update(normalized);
        return true;
    }
    if (!self.weatherOverlay->Start(normalized)) {
        self.weatherOverlay.reset();
        return false;
    }
    return true;
}

} // namespace lume::remake
