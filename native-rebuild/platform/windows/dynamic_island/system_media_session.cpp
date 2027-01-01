#include "platform/windows/dynamic_island/system_media_session.h"
#include "platform/windows/thread_util.h"
#include "platform/windows/dynamic_island/external_media_playback_intent.h"
#include "platform/windows/dynamic_island/media_timeline.h"
#include "platform/windows/dynamic_island/player_position.h"
#include "platform/windows/dynamic_island/netease_transport.h"
#include "platform/windows/dynamic_island/netease_artwork.h"
#include "platform/windows/dynamic_island/netease_lyrics.h"
#include <windows.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <wincrypt.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <utility>

namespace lume::platform::windows {
namespace {
using namespace winrt::Windows::Media::Control;
using Session = GlobalSystemMediaTransportControlsSession;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Properties = GlobalSystemMediaTransportControlsSessionMediaProperties;
using Media = dynamic_island::Media;
using Action = dynamic_island::Action;
template<class Operation> auto Await(const Operation& operation, int timeout = 600) {
    if (operation.wait_for(std::chrono::milliseconds(timeout)) != winrt::Windows::Foundation::AsyncStatus::Completed) {
        operation.Cancel();
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    return operation.GetResults();
}
std::wstring Safe(winrt::hstring value) { return value.c_str() ? std::wstring(value.c_str()) : std::wstring{}; }
std::string ImageData(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 8 || bytes.size() > 2 * 1024 * 1024) return {};
    DWORD encoded = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()), flags, nullptr, &encoded)) return {};
    std::string text(encoded, '\0');
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()), flags, text.data(), &encoded)) return {};
    text.resize(encoded);
    const bool png = bytes[0] == 0x89 && bytes[1] == 'P';
    return std::string(png ? "data:image/png;base64," : "data:image/jpeg;base64,") + text;
}
std::string Thumbnail(GlobalSystemMediaTransportControlsSessionMediaProperties const& properties) {
    try {
        auto reference = properties.Thumbnail();
        if (!reference) return {};
        auto stream = Await(reference.OpenReadAsync(), 350);
        const auto deadline = GetTickCount64() + 400;
        // Some players report Size() 0 for their thumbnail stream; read in chunks.
        auto reader = winrt::Windows::Storage::Streams::DataReader(stream.GetInputStreamAt(0));
        reader.InputStreamOptions(winrt::Windows::Storage::Streams::InputStreamOptions::Partial);
        std::vector<std::uint8_t> bytes;
        for (;;) {
            if (GetTickCount64() > deadline) return {};
            const auto count = Await(reader.LoadAsync(64 * 1024), 200);
            if (!count) break;
            const auto offset = bytes.size();
            if (offset + count > 2 * 1024 * 1024) return {};
            bytes.resize(offset + count);
            reader.ReadBytes(winrt::array_view<std::uint8_t>(bytes.data() + offset, bytes.data() + offset + count));
        }
        return ImageData(bytes);
    } catch (...) { return {}; }
}
// Artwork may be published after the track event. Decode its stream separately
// so a slow thumbnail cannot delay transport requests or the playback clock.
class ThumbnailReader {
    struct Job {
        std::string id, result;
        winrt::agile_ref<Properties> properties;
        std::function<void()> wake;
        std::atomic<bool> ready{false};
        Job(std::string key, const Properties& value, std::function<void()> notify)
            : id(std::move(key)), properties(value), wake(std::move(notify)) {}
        static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context) {
            std::unique_ptr<std::shared_ptr<Job>> owner(static_cast<std::shared_ptr<Job>*>(context));
            const auto job=*owner;
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                job->result=Thumbnail(job->properties.get());
                winrt::uninit_apartment();
            } catch (...) {}
            job->ready.store(true,std::memory_order_release);
            if(job->wake)job->wake();
        }
    };
    std::shared_ptr<Job> job_;
public:
    std::string Read(const std::string& id,const Properties& properties,const std::function<void()>& wake) {
        if(job_) {
            if(!job_->ready.load(std::memory_order_acquire))return {};
            auto done=std::exchange(job_,{});
            if(done->id==id)return std::move(done->result);
        }
        if(!properties)return {};
        auto job=std::make_shared<Job>(id,properties,wake);
        auto context=std::make_unique<std::shared_ptr<Job>>(job);
        if(TrySubmitThreadpoolCallback(Job::Run,context.get(),nullptr))context.release();
        else job->ready.store(true,std::memory_order_release);
        job_=std::move(job);
        return {};
    }
};
ExternalMediaTarget Target(const Media& media) { return ExternalMediaTargetOf(media.session, media.id); }
void Identify(Media& media, std::string key) {
    media.available = !media.title.empty();
    media.session = std::hash<std::string>{}(key);
    media.id = "system:" + std::to_string(media.session) + ":" +
        std::to_string(std::hash<std::wstring>{}(media.title + L"\n" + media.artist));
}
struct Source {
    Media media;
    Session session{nullptr};
    Properties properties{nullptr};
    std::optional<DomesticPlayer> player;
    bool slider = false, netease = false;
};
// NetEase's SMTC metadata can name only the lead artist while the player
// window caption lists every artist ("A/B" or "A / B"). Treat that as the
// same track so the exact window remains associated with the session and the
// NetEase clock fallback can supply duration/position while playing.
bool NeteaseArtistsCompatible(std::wstring_view metadata, std::wstring_view caption) {
    const auto trim = [](std::wstring_view value) {
        constexpr std::wstring_view blanks = L" \t\r\n\u00a0\u3000";
        const auto first = value.find_first_not_of(blanks);
        if (first == value.npos) return std::wstring_view{};
        return value.substr(first, value.find_last_not_of(blanks) - first + 1);
    };
    const auto extended = [&](std::wstring_view part, std::wstring_view whole) {
        part = trim(part);
        whole = trim(whole);
        if (part.empty() || whole.size() <= part.size() ||
            whole.compare(0, part.size(), part) != 0) return false;
        const auto rest = trim(whole.substr(part.size()));
        if (rest.empty()) return false;
        const wchar_t separator = rest.front();
        return separator == L'/' || separator == L'\uFF0F' || separator == L'&' ||
            separator == L',' || separator == L';' || separator == L'\u3001' || separator == L'|';
    };
    metadata = trim(metadata);
    caption = trim(caption);
    return metadata.empty() || caption.empty() || metadata == caption ||
        extended(metadata, caption) || extended(caption, metadata);
}
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
std::optional<Source> ReadSession(const Session& session) {
    if (!session) return {};
    const auto info = session.GetPlaybackInfo();
    if (!info || (info.PlaybackStatus() != Status::Playing && info.PlaybackStatus() != Status::Paused)) return {};
    Source source;
    source.session = session;
    auto& media = source.media;
    media.app = winrt::to_string(session.SourceAppUserModelId());
    if (media.app.empty() || media.app.size() > 4096) return {};
    source.properties = Await(session.TryGetMediaPropertiesAsync());
    if (!source.properties) return {};
    media.title = Safe(source.properties.Title());
    if (media.title.empty()) return {};
    media.artist = Safe(source.properties.Artist());
    Identify(media, media.app);
    media.playing = info.PlaybackStatus() == Status::Playing;
    const auto controls = info.Controls();
    media.canToggle = controls && (controls.IsPlayPauseToggleEnabled() ||
        (media.playing ? controls.IsPauseEnabled() : controls.IsPlayEnabled()));
    media.canPrevious = controls && controls.IsPreviousEnabled();
    media.canNext = controls && controls.IsNextEnabled();
    try {
        const auto rate = info.PlaybackRate();
        if (rate && std::isfinite(rate.Value()) && rate.Value() >= 0) media.playbackRate = rate.Value();
        const auto time = session.GetTimelineProperties();
        if (!time) return source;
        const auto reading = ReadMediaTimeline(
            std::chrono::duration<double>(time.EndTime() - time.StartTime()).count(),
            std::chrono::duration<double>(time.Position() - time.StartTime()).count(),
            std::chrono::duration<double>(winrt::clock::now() - time.LastUpdatedTime()).count(),
            time.LastUpdatedTime().time_since_epoch().count() > 0, media.playing, media.playbackRate);
        media.duration = reading.duration;
        media.position = reading.position;
        media.positionKnown = reading.known;
        media.canSeek = controls && controls.IsPlaybackPositionEnabled() && reading.known && reading.duration > 0;
    } catch (...) {} // A player can supply metadata even if its timeline is unavailable.
    return source;
}
Source FromWindow(const DomesticPlayer& player) {
    Source source;
    source.player = player;
    auto& media = source.media;
    media.app = player.app;
    media.title = player.title;
    media.artist = player.artist;
    media.duration = player.duration;
    Identify(media, "window:" + player.app + ":" + std::to_string(player.pid) + ":" +
        std::to_string(reinterpret_cast<uintptr_t>(player.window)) + ":" + std::to_string(player.processStarted));
    media.playing = player.audible;
    media.canToggle = media.canPrevious = media.canNext = false;
    return source;
}
// GetCurrentSession is only a preference: a paused browser or a player that
// has stopped sharing its metadata must not hide a playing music client.
struct Reader {
    Manager manager{nullptr};
    Manager::CurrentSessionChanged_revoker currentChanged;
    Manager::SessionsChanged_revoker sessionsChanged;
    Session observed{nullptr};
    Session::MediaPropertiesChanged_revoker trackChanged;
    Session::PlaybackInfoChanged_revoker playbackChanged;
    Session::TimelinePropertiesChanged_revoker timelineChanged;
    std::function<void()> signal;
    DomesticPlayers windows;
    std::vector<DomesticPlayer> players;
    std::string lastPlayingApp;
    ULONGLONG scanned = 0, audibleAt = 0, lastUIA = 0;
    std::shared_ptr<std::atomic<std::uint64_t>> artworkRevision = std::make_shared<std::atomic<std::uint64_t>>(0);
    std::uint64_t loadedArtworkRevision = 0;
    std::optional<ExternalMediaTarget> lastAudible;
    std::unique_ptr<PlayerPosition> position;
    NeteaseTransport netease;
    ThumbnailReader thumbnail;
    NeteaseArtworkReader neteaseArtwork;
    LyricsReader lyrics;
    std::string artworkId, artwork;
    std::optional<Source> selected;
    struct PendingSeek {
        ExternalMediaTarget target;
        double position;
        ULONGLONG sent;
    };
    std::optional<PendingSeek> awaiting;

    // Returning true from a transport request only means it was accepted.
    // Some versions acknowledge the command without moving their clock.
    void VerifySeek() {
        if (!selected) { awaiting.reset(); return; }
        auto& media = selected->media;
        const auto target = Target(media);
        if (awaiting && awaiting->target != target) awaiting.reset();
        if (awaiting) {
            const auto age = GetTickCount64() - awaiting->sent;
            const double elapsed = media.playing ? static_cast<double>(age) * media.playbackRate / 1000 : 0;
            const auto expected = std::min(media.duration, awaiting->position + elapsed);
            const auto tolerance = SamePlayerApp(media.app, "kugou.exe") ? std::max(1., media.duration / 100.) : 1.5;
            if (media.positionKnown && (std::abs(media.position - expected) < tolerance ||
                std::abs(media.position - awaiting->position) < tolerance)) awaiting.reset();
            else if (age > 2600) awaiting.reset();
        }
    }

    std::optional<Source> System() {
        if (!manager) {
            manager = Await(Manager::RequestAsync(), 1200);
            if (manager) try {
                const auto notify = [wake = signal](const auto&, const auto&) { wake(); };
                currentChanged = manager.CurrentSessionChanged(winrt::auto_revoke, notify);
                sessionsChanged = manager.SessionsChanged(winrt::auto_revoke, notify);
            } catch (...) {} // Continue periodic reads on a limited implementation.
        }
        if (!manager) return {};
        std::optional<Source> best;
        int score = -1;
        Session current{nullptr};
        try { current = manager.GetCurrentSession(); } catch (...) {}
        auto consider = [&](const Session& session, bool preferred) {
            try {
                if (!session) return;
                const auto info = session.GetPlaybackInfo();
                if (!info) return;
                const auto app = winrt::to_string(session.SourceAppUserModelId());
                const bool playing = info.PlaybackStatus() == Status::Playing;
                const int priority = PlayerPriority(app, playing, preferred, false) +
                    (!playing && SamePlayerApp(app, lastPlayingApp) ? 2 : 0);
                if (priority <= score) return;
                if (auto candidate = ReadSession(session)) { best = std::move(candidate); score = priority; }
            } catch (...) {} // isolate stale sessions from the rest of the list
        };
        consider(current, true);
        if (score < PlayerPriority("qqmusic.exe", true, true, false)) try {
            for (const auto& session : manager.GetSessions()) {
                if (session != current) consider(session, false);
            }
        } catch (...) { manager = nullptr; }
        return best;
    }
    void Refresh(bool rescan) {
        const auto now = GetTickCount64();
        // Window captions can change without any Windows media event, and
        // sometimes settle just after the system metadata changed.
        if (rescan || !scanned || now - scanned >= 250 || (selected && selected->player &&
            now - scanned >= 90 && !StillCurrent(*selected->player))) {
            players = windows.Scan();
            scanned = now;
        }
        // A paused app gaining foreground is not a request to switch players.
        // Prefer the last actual playback until a new source starts.
        std::optional<Source> best;
        try { best = System(); } catch (...) { manager = nullptr; }
        const auto session = best ? best->session : Session{nullptr};
        if (session != observed) {
            trackChanged.revoke();
            playbackChanged.revoke();
            timelineChanged.revoke();
            observed = session;
            artworkRevision->fetch_add(1, std::memory_order_relaxed);
            if (observed) try {
                const auto notify = [wake = signal](const auto&, const auto&) { wake(); };
                trackChanged = observed.MediaPropertiesChanged(winrt::auto_revoke,
                    [revision = artworkRevision, wake = signal](const auto&, const auto&) {
                        revision->fetch_add(1, std::memory_order_relaxed);
                        wake();
                    });
                playbackChanged = observed.PlaybackInfoChanged(winrt::auto_revoke, notify);
                timelineChanged = observed.TimelinePropertiesChanged(winrt::auto_revoke, notify);
            } catch (...) {}
        }
        std::optional<Source> fallback;
        int matches = 0;
        for (const auto& player : players) {
            if (best && SamePlayerApp(best->media.app, player.app) &&
                (player.title.empty() ||
                 (best->media.title == player.title &&
                  (best->media.artist.empty() || best->media.artist == player.artist ||
                   (SamePlayerApp(best->media.app, "cloudmusic.exe") &&
                    NeteaseArtistsCompatible(best->media.artist, player.artist)))))) {
                if (player.audible && SamePlayerApp(player.app, "sodamusic.exe")) best->media.playing = true;
                if (!player.title.empty()) {
                    if (best->player && player.pid == best->player->pid) {
                        if (IsWindowVisible(best->player->window) || !IsWindowVisible(player.window)) continue;
                    } else ++matches;
                    best->player = player;
                }
                continue;
            }
            if (player.title.empty()) continue;
            auto candidate = FromWindow(player);
            if (candidate.media.playing) {
                lastAudible = Target(candidate.media);
                audibleAt = now;
            } else if (lastAudible == Target(candidate.media) && now - audibleAt < 1800) {
                candidate.media.playing = true; // bridge short gaps between audio peak samples
            }
            if (!fallback || (candidate.media.playing && !fallback->media.playing) ||
                (candidate.media.playing == fallback->media.playing &&
                 (SamePlayerApp(candidate.media.app, lastPlayingApp) ||
                  (!SamePlayerApp(fallback->media.app, lastPlayingApp) && selected &&
                   Target(candidate.media) == Target(selected->media))))) fallback = std::move(candidate);
        }
        if (matches > 1) best->player.reset();
        if (fallback && (!best || (!best->media.playing && SamePlayerApp(fallback->media.app, lastPlayingApp) &&
             !SamePlayerApp(best->media.app, lastPlayingApp)) ||
            PlayerPriority(fallback->media.app, fallback->media.playing, false, true) >
            PlayerPriority(best->media.app, best->media.playing, true, false))) best = std::move(fallback);
        bool waitForClock = false;
        if (best && best->player && best->player->app == "cloudmusic.exe" && !best->media.canSeek) {
            auto& media = best->media;
            waitForClock = !selected || Target(selected->media) != Target(media);
            if (const auto clock = netease.Read(*best->player); clock &&
                (!media.duration || std::abs(media.duration - clock->duration) <= 2)) {
                media.position = clock->position;
                media.duration = clock->duration;
                media.positionKnown = true;
                media.playing = clock->playing;
                best->netease = true;
                media.canSeek = clock->seekable;
                if (!best->session) media.canToggle = media.canPrevious = media.canNext = true;
            }
        } else netease = {};
        if (best && best->player && !best->netease && !waitForClock &&
            (!best->media.positionKnown || !best->media.duration || !best->media.canSeek)) {
            lastUIA = now;
            if (!position) position = std::make_unique<PlayerPosition>();
            auto& media = best->media;
            best->player->duration = media.duration;
            if (const auto time = position->Read(*best->player)) {
                const double tolerance = SamePlayerApp(media.app, "kugou.exe") ? std::max(2., media.duration / 100.) : 2.;
                const bool aligned = (!media.duration || std::abs(media.duration - time->duration) <= 2) &&
                    (!media.positionKnown || !media.duration || std::abs(media.position - time->position) <= tolerance);
                if (aligned && (!media.positionKnown || !media.duration)) {
                    media.duration = time->duration;
                    media.position = time->position;
                    media.positionKnown = true;
                    media.percentage = time->percentage;
                    media.playbackRate = 0;
                }
                if (!best->session) media.playing |= time->advancing;
                if (aligned && time->canSeek && !media.canSeek && !SamePlayerApp(media.app, "bodian_pc.exe") &&
                    (!best->session || (!media.artist.empty() && media.artist == best->player->artist))) {
                    media.duration = time->duration;
                    media.canSeek = best->slider = true;
                }
            }
        } else if (now - lastUIA > 3000) position.reset();
        // Only use artwork provided by the local Windows media session.
        if (best && best->properties) {
            const auto revision = artworkRevision->load(std::memory_order_relaxed);
            if (best->media.id != artworkId) {
                artworkId = best->media.id;
                artwork.clear();
            }
            if (artwork.empty() || revision != loadedArtworkRevision) {
                auto updated = thumbnail.Read(best->media.id + "\n" + std::to_string(revision), best->properties, signal);
                if (!updated.empty()) {
                    artwork = std::move(updated);
                    loadedArtworkRevision = revision;
                }
            }
            // Some players (notably NetEase Cloud Music) publish the SMTC
            // thumbnail late or not at all. Fall back to the client's own
            // play-history cover lookup on the shared media thread so a song
            // does not open with a blank placeholder while waiting.
            if (artwork.empty() && SamePlayerApp(best->media.app, "cloudmusic.exe") &&
                !best->media.title.empty() && !best->media.artist.empty()) {
                auto bytes = neteaseArtwork.Read(best->media.title, best->media.artist, best->media.duration);
                if (!bytes.empty()) artwork = ImageData(bytes);
            }
            best->media.artwork = artwork;
        } else { artworkId.clear(); artwork.clear(); }
        // An old drag in seconds must not become a percentage (or vice versa).
        if (best && best->media.percentage) best->media.id += ":percent";
        if (!best) lastPlayingApp.clear();
        else if (best->media.playing) lastPlayingApp = best->media.app;
        else if (IsDomesticApp(best->media.app)) best->media.canSeek = false;
        selected = std::move(best);
        VerifySeek();
    }
};
} // namespace

struct SystemMediaSession::Impl : std::enable_shared_from_this<SystemMediaSession::Impl> {
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<Media> latest;
    struct Request {
        Action action;
        ExternalMediaTarget target;
        bool playing = false;
        std::uint64_t revision = 0;
        std::optional<double> seconds;
        double duration = 0;
        ULONGLONG queuedAt = GetTickCount64();
    };
    std::deque<Request> controls;
    std::map<const SystemMediaSession*, std::pair<HWND, UINT>> views;
    std::optional<Request> preview;
    std::uint64_t seekRevision = 0;
    ExternalMediaPlaybackIntent playbackIntent;
    ULONGLONG fastUntil = 0, requested = 0, latestAt = 0;
    bool stop = false, done = false, start = false;

    void Dispatch(Reader& reader, const Request& request) {
        if (!reader.selected || Target(reader.selected->media) != request.target) return;
        const auto& source = *reader.selected;
        const auto& session = source.session;
        // Re-read the exact session bound to the displayed track, never the
        // system's newly focused one. Reject a track change during a drag.
        auto fresh = session ? ReadSession(session) : std::optional<Source>{};
        if (fresh && source.media.percentage) {
            if (request.seconds && fresh->media.duration > 0) return;
            fresh->media.id += ":percent";
        }
        if (session && (!fresh || Target(fresh->media) != request.target)) return;
        {
            std::lock_guard lock(mutex);
            if (stop || GetTickCount64() - request.queuedAt >= 2000 ||
                (request.seconds && request.revision != seekRevision)) return;
        }
        if (request.seconds) {
            // Soda Music starts playback if a seek reaches a paused song.
            if (fresh && IsDomesticApp(fresh->media.app) && !fresh->media.playing) return;
            reader.awaiting.reset();
            const Reader::PendingSeek sent{request.target, *request.seconds, GetTickCount64()};
            if (source.netease && source.player) {
                if (reader.netease.Seek(*source.player, *request.seconds, request.duration)) reader.awaiting = sent;
                return;
            }
            if (source.slider && reader.position && source.player && StillCurrent(*source.player)) {
                if (reader.position->Seek(*source.player, *request.seconds, request.duration)) reader.awaiting = sent;
                return;
            }
            if (!fresh || !fresh->media.canSeek || std::abs(fresh->media.duration - request.duration) > .5) return;
            const auto timeline = session.GetTimelineProperties();
            if (!timeline) return;
            const auto position = timeline.StartTime() + winrt::Windows::Foundation::TimeSpan{
                static_cast<std::int64_t>(std::llround(*request.seconds * 10000000.0))};
            if (position > timeline.EndTime() || (timeline.MaxSeekTime() > timeline.MinSeekTime() &&
                (position < timeline.MinSeekTime() || position > timeline.MaxSeekTime()))) return;
            if (Await(session.TryChangePlaybackPositionAsync(position.count()))) reader.awaiting = sent;
        } else if (!session && source.netease && source.player) {
            const auto clock = reader.netease.Read(*source.player);
            if (!clock || std::abs(clock->duration - source.media.duration) > .1) return;
            if (request.action == Action::Toggle) {
                std::lock_guard lock(mutex);
                if (clock->playing == request.playing ||
                    !playbackIntent.IsCurrent({request.revision, request.target, request.playing}, GetTickCount64())) return;
            }
            const int command = request.action == Action::Toggle ? APPCOMMAND_MEDIA_PLAY_PAUSE :
                request.action == Action::Next ? APPCOMMAND_MEDIA_NEXTTRACK : APPCOMMAND_MEDIA_PREVIOUSTRACK;
            const auto window = source.player->window;
            DWORD_PTR result = 0;
            if (StillCurrent(*source.player))
                SendMessageTimeoutW(window, WM_APPCOMMAND, reinterpret_cast<WPARAM>(window), MAKELPARAM(0, command),
                    SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT | SMTO_BLOCK, 250, &result);
        } else if (fresh && request.action == Action::Toggle && fresh->media.canToggle) {
            {
                std::lock_guard lock(mutex);
                if (!playbackIntent.IsCurrent({request.revision, request.target, request.playing}, GetTickCount64())) return;
            }
            if (fresh->media.playing == request.playing) return;
            const auto capabilities = session.GetPlaybackInfo().Controls();
            if (request.playing && capabilities.IsPlayEnabled()) Await(session.TryPlayAsync());
            else if (!request.playing && capabilities.IsPauseEnabled()) Await(session.TryPauseAsync());
            else if (capabilities.IsPlayPauseToggleEnabled()) Await(session.TryTogglePlayPauseAsync());
        } else if (fresh && request.action == Action::Previous && fresh->media.canPrevious) Await(session.TrySkipPreviousAsync());
        else if (fresh && request.action == Action::Next && fresh->media.canNext) Await(session.TrySkipNextAsync());
    }
    void Poll() {
        Reader reader;
        auto changed = [weak = weak_from_this()] {
            if (auto impl = weak.lock()) {
                std::lock_guard lock(impl->mutex);
                if (!impl->stop && impl->requested && GetTickCount64() - impl->requested < 3000) {
                    impl->start = true;
                    impl->wake.notify_one();
                }
            }
        };
        for (;;) {
            std::deque<Request> pending;
            bool rescan = false;
            {
                std::unique_lock lock(mutex);
                const auto signaled = [this] { return stop || start || !controls.empty(); };
                if (!requested) {
                    // Snapshot wakes the reader when a consumer returns. Keep
                    // the stop/controls predicate shared with timed waits.
                    wake.wait(lock, signaled);
                } else {
                    const auto delay = GetTickCount64() < fastUntil ? 60 : 250;
                    wake.wait_for(lock, std::chrono::milliseconds(delay), signaled);
                }
                if (stop) break;
                rescan = start;
                start = false;
                pending.swap(controls);
                if (pending.empty() && (!requested || GetTickCount64() - requested > 3000)) {
                    requested = 0;
                    latest.reset(); preview.reset();
                    lock.unlock();
                    reader = {};
                    continue;
                }
            }
            if (!reader.signal) reader.signal = changed;
            for (const auto& request : pending) {
                if (request.seconds) reader.awaiting.reset();
                if (request.action == Action::Next || request.action == Action::Previous) reader.scanned = 0;
                try { Dispatch(reader, request); } catch (...) {} // refresh against the actual player below
            }
            try { reader.Refresh(rescan); } catch (...) { reader.selected.reset(); }
            try {
                if (reader.selected) {
                    auto& media = reader.selected->media;
                    if (media.available && !media.title.empty() && !media.artist.empty()) {
                        if (auto cues = reader.lyrics.Read(media.title, media.artist, media.duration, media.app)) {
                            if (media.positionKnown && !media.percentage) media.lyrics = std::move(cues);
                        }
                    }
                }
            } catch (...) {}
            std::lock_guard lock(mutex);
            const auto* next = reader.selected ? &reader.selected->media : nullptr;
            bool repaint = static_cast<bool>(latest) != (next != nullptr);
            if (latest && next) {
                repaint = latest->id != next->id || latest->playing != next->playing ||
                    latest->artwork != next->artwork || latest->positionKnown != next->positionKnown ||
                    latest->title != next->title || latest->artist != next->artist ||
                    latest->duration != next->duration || latest->canSeek != next->canSeek ||
                    latest->canNext != next->canNext || latest->canPrevious != next->canPrevious ||
                    latest->canToggle != next->canToggle || latest->lyrics != next->lyrics ||
                    std::abs(latest->position - next->position) > 2;
            }
            // Read the first clock and pending cover again promptly on a
            // transition. Normal steady-state playback keeps its idle cadence.
            if (next && (!latest || latest->id != next->id)) fastUntil = std::max(fastUntil, GetTickCount64() + 1800);
            if (reader.selected) latest = reader.selected->media;
            else latest.reset();
            latestAt = GetTickCount64();
            if (preview && (!latest || preview->target != Target(*latest) ||
                latestAt - preview->queuedAt > 2600 || (!reader.awaiting && controls.empty()))) {
                preview.reset();
                repaint = true;
            }
            playbackIntent.Observe(latest ? std::optional<ExternalMediaTarget>(Target(*latest)) : std::nullopt,
                latest && latest->playing, latestAt);
            if (repaint) Repaint();
        }
    }
    void Repaint() const {
        for (const auto& view : views)
            PostMessageW(view.second.first, view.second.second, 0, 0);
    }
    bool Fresh() const { return !stop && latest && latest->available && GetTickCount64() - latestAt <= 3000; }
    void Notify() {
        requested = GetTickCount64();
        fastUntil = requested + 1500;
        wake.notify_one();
    }
};

// One MTA reader and at most one lazy UIA worker for island, Dock and all
// widgets. The final consumer shuts down both even on an unresponsive player.
struct SystemMediaSession::Worker {
    std::shared_ptr<Impl> state = std::make_shared<Impl>();
    std::thread thread{[impl = state] {
        platform::windows::NameCurrentThread(L"Lume.SystemMedia");
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            impl->Poll();
            winrt::uninit_apartment();
        } catch (...) {}
        std::lock_guard lock(impl->mutex);
        impl->done = true;
        impl->wake.notify_all();
    }};
    ~Worker() {
        std::unique_lock lock(state->mutex);
        state->stop = true;
        state->wake.notify_all();
        const bool finished = state->wake.wait_for(lock, std::chrono::milliseconds(1500), [this] { return state->done; });
        lock.unlock();
        if (finished) thread.join();
        else thread.detach();
    }
};
SystemMediaSession::SystemMediaSession() {
    static std::mutex mutex;
    static std::weak_ptr<Worker> shared;
    std::lock_guard lock(mutex);
    worker_ = shared.lock();
    if (!worker_) shared = worker_ = std::make_shared<Worker>();
    impl_ = worker_->state;
}
SystemMediaSession::~SystemMediaSession() { Watch(nullptr, 0); }
void SystemMediaSession::Watch(HWND window, UINT message) {
    std::lock_guard lock(impl_->mutex);
    if (window && message >= WM_APP && message <= 0xbfff) impl_->views[this] = {window, message};
    else impl_->views.erase(this);
}
std::optional<Media> SystemMediaSession::Snapshot() {
    std::lock_guard lock(impl_->mutex);
    const auto now = GetTickCount64();
    if (!impl_->requested || now - impl_->requested > 3000) {
        impl_->start = true;
        impl_->wake.notify_one();
    }
    impl_->requested = now;
    if (!impl_->Fresh()) return {};
    auto media = impl_->latest;
    media->playing = impl_->playbackIntent.Project(Target(*media), media->playing, now);
    if (impl_->preview && impl_->preview->target == Target(*media) &&
        now - impl_->preview->queuedAt < 2600) {
        media->position = *impl_->preview->seconds;
    } else if (media->playing && media->positionKnown && !media->percentage)
        media->position = std::min(media->duration > 0 ? media->duration : 604800.0,
            media->position + static_cast<double>(now - impl_->latestAt) * media->playbackRate / 1000);
    return media;
}
void SystemMediaSession::Control(Action action, std::uint64_t session, std::string_view id) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->Fresh() || impl_->controls.size() >= 32) return;
    const auto& media = *impl_->latest;
    if (media.session != session || media.id != id) return;
    if ((action == Action::Previous && media.canPrevious) || (action == Action::Next && media.canNext)) {
        impl_->controls.push_back({action, Target(media)});
        impl_->Notify();
    }
}
bool SystemMediaSession::Seek(std::uint64_t session, std::string_view id, double seconds) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->Fresh()) return false;
    const auto& media = *impl_->latest;
    if (!media.canSeek || !media.positionKnown || media.session != session || media.id != id ||
        !std::isfinite(seconds) || seconds < 0 || seconds > media.duration || !(media.duration > 0)) return false;
    auto& queue = impl_->controls;
    queue.erase(std::remove_if(queue.begin(), queue.end(), [](const auto& r) { return r.seconds.has_value(); }), queue.end());
    if (queue.size() >= 32) return false;
    queue.push_back({Action::Toggle, Target(media), false, ++impl_->seekRevision, seconds, media.duration});
    impl_->preview = queue.back();
    impl_->Repaint();
    impl_->Notify();
    impl_->fastUntil = impl_->requested + 2700;
    return true;
}
std::optional<Media> SystemMediaSession::SetPlaying(std::uint64_t session, std::string_view id, bool playing) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->Fresh() || !impl_->latest->canToggle) return {};
    const auto target = ExternalMediaTargetOf(session, id);
    const auto observed = Target(*impl_->latest);
    if (target != observed) return {};
    auto& queue = impl_->controls;
    queue.erase(std::remove_if(queue.begin(), queue.end(), [](const auto& r) { return r.revision != 0 && !r.seconds; }), queue.end());
    if (queue.size() >= 32) return {};
    const auto intent = impl_->playbackIntent.Set(target, observed, playing, GetTickCount64());
    if (!intent) return {};
    queue.push_back({Action::Toggle, target, playing, intent->revision});
    impl_->Notify();
    auto result = impl_->latest;
    result->playing = playing;
    return result;
}
} // namespace lume::platform::windows
