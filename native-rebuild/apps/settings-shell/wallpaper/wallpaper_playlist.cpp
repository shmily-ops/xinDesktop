#include "apps/settings-shell/wallpaper/wallpaper_playlist.h"
#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace lume::remake {
namespace {
using Json = nlohmann::json;
using Store = platform::windows::LocalSettingsFileStore;
namespace fs = std::filesystem;
constexpr std::size_t MaxBytes = 2u * 1024u * 1024u;
constexpr int Timed = 0, Startup = 1, Manual = 2;
constexpr int MaxInterval = 24 * 60 * 60 - 1;

bool Valid(const WallpaperPlaylistSettings& prefs) {
    if (prefs.mode < Timed || prefs.mode > Manual || prefs.intervalSeconds < 1 || prefs.intervalSeconds > MaxInterval ||
        prefs.durationMs < 0 || prefs.durationMs > 3000 || prefs.ids.size() > wallpaper::kMaxLibraryItems)
        return false;
    std::unordered_set<std::string> seen;
    for (auto id : prefs.ids) {
        if (!wallpaper::IsSafeWallpaperId(id)) return false;
        for (char& ch : id) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (!seen.insert(std::move(id)).second) return false;
    }
    return true;
}

// Fail closed on corrupt or newer documents. In particular a malformed mode
// must not silently switch a manual playlist to timed desktop changes.
bool Load(const std::string& path, WallpaperPlaylistSettings& settings) {
    Store files;
    if (!files.Exists(path)) return true;
    std::string data;
    if (!files.ReadBounded(path, MaxBytes, data)) return false;
    std::unordered_set<std::string> keys;
    std::size_t items = 0;
    const auto doc = Json::parse(data, [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 2 || (event == Json::parse_event_t::key &&
            (depth != 1 || !keys.insert(value.get<std::string>()).second)) ||
            (event == Json::parse_event_t::value && depth == 2 && ++items > wallpaper::kMaxLibraryItems))
            throw std::invalid_argument("invalid wallpaper playlist");
        return true;
    });
    const auto integer = [&](const char* key, int minValue, int maxValue) {
        const auto& value = doc.at(key);
        if (!value.is_number_integer() || value < minValue || value > maxValue)
            throw std::invalid_argument("invalid wallpaper playlist field");
        return value.get<int>();
    };
    if (!doc.is_object() || doc.size() != 7 || !doc.at("ids").is_array()) return false;
    const int version = integer("version", 1, 2);
    WallpaperPlaylistSettings next;
    next.mode = integer("mode", Timed, Manual);
    // Read older profiles in place. Only a successful user edit writes v2.
    next.intervalSeconds = version == 1 ? integer("minutes", 1, 1439) * 60 :
        integer("intervalSeconds", 1, MaxInterval);
    next.durationMs = integer("durationMs", 0, 3000);
    next.fade = doc.at("fade").get<bool>();
    next.random = doc.at("random").get<bool>();
    next.ids = doc.at("ids").get<std::vector<std::string>>();
    if (!Valid(next)) return false;
    settings = std::move(next);
    return true;
}

bool Write(const std::string& path, const WallpaperPlaylistSettings& next) {
    const auto data = Json{{"version", 2}, {"ids", next.ids}, {"mode", next.mode},
        {"intervalSeconds", next.intervalSeconds},
        {"random", next.random}, {"fade", next.fade}, {"durationMs", next.durationMs}}.dump();
    if (data.size() > MaxBytes) return false;
    Store files;
    std::error_code error;
    fs::create_directories(fs::u8path(path).parent_path(), error);
    if (error) return false;
    const std::string tmp = path + ".tmp";
    if (files.Write(tmp, data) && files.Rename(tmp, path)) return true;
    files.Remove(tmp);
    return false;
}

bool LocalItem(const WallpaperItem& item) {
    return item.inLibrary && item.downloaded && !item.missing;
}

// Use the active wallpaper rather than a persisted cursor. A user selecting
// another playlist entry between ticks naturally changes where we continue.
std::string Next(const WallpaperPlaylistSettings& settings, const WallpaperState& state,
        const std::string& current) {
    std::unordered_set<std::string_view> local;
    for (const auto& item : state.items)
        if (LocalItem(item) && (!item.video || state.playerAvailable)) local.insert(item.id);
    const auto& ids = settings.ids;
    const auto active = std::find(ids.begin(), ids.end(), current);
    const auto begin = active == ids.end() ? 0u : static_cast<std::size_t>(active - ids.begin()) + 1u;
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto index = (begin + i) % ids.size();
        if (ids[index] == current || !local.count(ids[index])) continue;
        if (!settings.random) return ids[index];
        candidates.push_back(index);
    }
    if (candidates.empty()) return {};
    static thread_local std::minstd_rand engine(static_cast<unsigned>(GetTickCount64() ^ GetCurrentProcessId()));
    return ids[candidates[std::uniform_int_distribution<std::size_t>(0, candidates.size() - 1)(engine)]];
}
}

void WallpaperPlaylist::Initialize(HWND owner, const std::string& wallpaperRoot) {
    Shutdown();
    try {
        if (wallpaperRoot.find('\0') != std::string::npos) return;
        const auto dir = fs::u8path(wallpaperRoot);
        if (!dir.is_absolute()) return;
        path_ = (dir / "playlist.json").u8string();
        writable_ = Load(path_, settings_);
        if (!writable_) return;
        owner_ = owner;
        if (settings_.mode == Startup) StartRead(false);
        else Schedule();
    } catch (...) { Shutdown(); }
}

void WallpaperPlaylist::Shutdown() {
    if (owner_ && due_) KillTimer(owner_, Timer);
    due_ = 0;
    owner_ = nullptr;
    EndRead();
    settings_ = {};
    path_.clear();
    writable_ = false;
}

bool WallpaperPlaylist::Contains(const std::string& id) const {
    return std::find(settings_.ids.begin(), settings_.ids.end(), id) != settings_.ids.end();
}

bool WallpaperPlaylist::Toggle(const std::string& id) {
    auto next = settings_;
    const auto found = std::find(next.ids.begin(), next.ids.end(), id);
    if (found == next.ids.end()) {
        const auto& items = controller_.State().items;
        if (std::none_of(items.begin(), items.end(), [&](const WallpaperItem& item) {
            return item.id == id && LocalItem(item);
        })) return false;
        next.ids.push_back(id);
    } else next.ids.erase(found);
    return Save(std::move(next));
}

bool WallpaperPlaylist::Save(WallpaperPlaylistSettings next) {
    try {
        if (!writable_ || !Valid(next) || !Write(path_, next)) return false;
        const bool restart = next.mode != settings_.mode || next.intervalSeconds != settings_.intervalSeconds ||
            next.ids != settings_.ids;
        settings_ = std::move(next);
        if (restart) {
            EndRead();
            controller_.ResumePlaylist();
            Schedule();
        }
        return true;
    } catch (...) { return false; }
}

void WallpaperPlaylist::Schedule() {
    if (owner_ && due_) KillTimer(owner_, Timer);
    due_ = 0;
    if (!owner_ || settings_.mode != Timed || settings_.ids.empty()) return;
    const UINT period = static_cast<UINT>(settings_.intervalSeconds) * 1000u;
    const auto due = GetTickCount64() + period;
    if (SetTimer(owner_, Timer, period, nullptr)) due_ = due;
}

void WallpaperPlaylist::Tick() {
    // A queued WM_TIMER can outlive KillTimer or an interval change.
    if (!due_) return;
    const auto now = GetTickCount64();
    if (now < due_) {
        // Coarse clock rounding can also deliver a timer just before its deadline.
        // Re-arm for the remainder, not a second full interval.
        SetTimer(owner_, Timer, static_cast<UINT>(due_ - now), nullptr);
        return;
    }
    Schedule();
    StartRead(false);
}

bool WallpaperPlaylist::PlayNext() {
    return StartRead(true);
}

bool WallpaperPlaylist::StartRead(bool manual) {
    if (pending_ || settings_.ids.empty() || (!manual && controller_.PlaylistStopped()) ||
        !controller_.BeginPlaylistRead()) return false;
    pending_ = true;
    revision_ = controller_.PlaybackRevision();
    manual_ = manual;
    if (!controller_.State().itemsVersion) return true;
    return Advance();
}

void WallpaperPlaylist::EndRead() {
    if (!pending_) return;
    pending_ = false;
    controller_.EndPlaylistRead();
}

void WallpaperPlaylist::DataChanged() {
    if (!pending_) return;
    const auto& state = controller_.State();
    if (revision_ != controller_.PlaybackRevision() || (!state.itemsVersion && !state.error.empty())) EndRead();
    else if (state.itemsVersion) Advance();
}

bool WallpaperPlaylist::Advance() {
    const auto& state = controller_.State();
    const auto chooseDisplay = [&]() -> const WallpaperDisplay* {
        // Prefer a display already playing a playlist member. A second screen
        // with an unrelated wallpaper keeps its own selection.
        const WallpaperDisplay* fallback = nullptr;
        const WallpaperDisplay* member = nullptr;
        bool hasMember = false;
        for (const auto& display : state.displays) {
            if (!fallback || display.primary) fallback = &display;
            if (!Contains(display.wallpaperId)) continue;
            hasMember = true;
            if (display.autoPaused || display.state == "paused") continue;
            if (!member || display.primary) member = &display;
        }
        // Pausing the current screen must not move the playlist to an
        // unrelated screen while the original screen is unavailable.
        if (hasMember) return member;
        if (fallback && (fallback->autoPaused || fallback->state == "paused")) return nullptr;
        return fallback;
    };
    bool submitted = false;
    const auto* target = chooseDisplay();
    if (target && (manual_ || (!state.busy && state.queued.empty()))) {
        const auto id = Next(settings_, state, target->wallpaperId);
        if (!id.empty()) {
            const bool shared = !target->wallpaperId.empty() && std::all_of(state.displays.begin(), state.displays.end(),
                [target](const auto& d) { return d.wallpaperId == target->wallpaperId && !d.autoPaused && d.state != "paused"; });
            // Leave a visible still period even with a one-second timer. Retain the
            // requested duration for manual playback and longer intervals.
            int fadeMs = settings_.fade ? settings_.durationMs : 0;
            if (settings_.mode == Timed && !manual_)
                fadeMs = std::min(fadeMs, settings_.intervalSeconds * 800);
            submitted = controller_.ApplyForPlaylist(id, shared ? 0 : target->id, fadeMs);
        }
    }
    EndRead();
    return submitted;
}
}
