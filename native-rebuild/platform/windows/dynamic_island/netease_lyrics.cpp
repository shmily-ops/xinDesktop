#include "platform/windows/dynamic_island/netease_lyrics.h"
#include "core/music/music_lyrics.h"
#include "platform/windows/dynamic_island/domestic_player.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lume::platform::windows {
namespace {

using Json = nlohmann::json;
constexpr std::size_t kMaxTextBytes = 8192;
constexpr std::size_t kMaxResponseBytes = 512 * 1024;
constexpr double kDurationToleranceSeconds = 3.0;
// A track switch can race the client's history commit by a few hundred ms.
// Retry densely for a short window instead of leaving the card blank for tens
// of seconds; each delay follows the previous failed attempt.
constexpr int kMaxAttempts = 4;
constexpr ULONGLONG kRetryDelaysMs[] = {500, 1000, 2000};
ULONGLONG RetryDelay(int failedAttempts) {
    const std::size_t index = static_cast<std::size_t>(std::min(std::max(failedAttempts - 1, 0), 2));
    return kRetryDelaysMs[index];
}

struct Internet {
    HINTERNET handle;
    ~Internet() { if (handle) WinHttpCloseHandle(handle); }
};

std::wstring WideFromUtf8(std::string_view text) {
    if (text.empty() || text.size() > kMaxTextBytes || text.find('\0') != std::string_view::npos) return {};
    const int size = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (count <= 0 || count > static_cast<int>(kMaxTextBytes)) return {};
    std::wstring out(static_cast<std::size_t>(count), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, out.data(), count) != count) return {};
    return out;
}

std::string Utf8FromWide(std::wstring_view text) {
    if (text.empty() || text.size() > 4096) return {};
    const int size = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (count <= 0 || count > 16384) return {};
    std::string out(static_cast<std::size_t>(count), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, out.data(), count, nullptr, nullptr) != count)
        return {};
    return out;
}

std::wstring TrimWide(std::wstring_view text) {
    constexpr std::wstring_view spaces = L" \t\r\n\u00a0\u3000";
    const auto first = text.find_first_not_of(spaces);
    if (first == std::wstring_view::npos) return {};
    const auto last = text.find_last_not_of(spaces);
    return std::wstring(text.substr(first, last - first + 1));
}

std::wstring LowerAscii(std::wstring text) {
    for (auto& ch : text)
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    return text;
}

std::wstring TitleKey(std::wstring_view title) {
    return LowerAscii(TrimWide(title));
}

// Drop punctuation and whitespace so "A / B" and "A、B" compare equal.
std::wstring ArtistKey(std::wstring_view artist) {
    std::wstring out;
    for (const auto ch : artist) {
        if (ch >= L'A' && ch <= L'Z') out.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
        else if ((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') ||
            (ch >= 0x4e00 && ch <= 0x9fff) || (ch >= 0x3040 && ch <= 0x30ff)) out.push_back(ch);
    }
    return out;
}

std::string_view JsonString(const Json* value) {
    if (!value || !value->is_string()) return {};
    return value->get_ref<const std::string&>();
}

const Json* Field(const Json& obj, const char* key) {
    if (!obj.is_object()) return nullptr;
    const auto it = obj.find(key);
    return it == obj.end() ? nullptr : &*it;
}

bool JsonFlag(const Json& obj, const char* key) {
    const auto* value = Field(obj, key);
    if (!value) return false;
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number_integer()) return value->get<std::int64_t>() != 0;
    if (value->is_string()) {
        const auto text = value->get_ref<const std::string&>();
        return text == "true" || text == "1";
    }
    return false;
}

std::wstring JsonId(const Json* value) {
    std::string text;
    if (!value) return {};
    if (value->is_number_unsigned()) text = std::to_string(value->get<std::uint64_t>());
    else if (value->is_number_integer()) {
        const auto number = value->get<std::int64_t>();
        if (number > 0) text = std::to_string(number);
    } else if (value->is_string()) text = value->get_ref<const std::string&>();
    if (text.empty() || text.size() > 20 || text[0] == '0') return {};
    for (const auto ch : text)
        if (ch < '0' || ch > '9') return {};
    return std::wstring(text.begin(), text.end());
}

bool MatchArtistList(const Json& artists, std::wstring_view artist) {
    if (!artists.is_array() || artists.empty() || artists.size() > 32 || artist.empty() || artist.size() > 512)
        return false;
    std::wstring joined;
    for (const auto& item : artists) {
        if (!item.is_object()) return false;
        const auto name = WideFromUtf8(JsonString(Field(item, "name")));
        if (name.empty()) return false;
        joined += ArtistKey(name);
    }
    const auto key = ArtistKey(artist);
    if (key.empty() || joined.empty()) return false;
    return key == joined || key.find(joined) != std::wstring::npos || joined.find(key) != std::wstring::npos;
}

std::wstring PercentEncode(std::string_view text) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::wstring out;
    out.reserve(text.size() * 3);
    for (const unsigned char byte : text) {
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' || byte == '.' || byte == '~') {
            out.push_back(static_cast<wchar_t>(byte));
        } else {
            out.push_back(L'%');
            out.push_back(static_cast<wchar_t>(digits[byte >> 4]));
            out.push_back(static_cast<wchar_t>(digits[byte & 0x0f]));
        }
    }
    return out;
}

std::string HttpGet(const std::wstring& path) {
    Internet session{WinHttpOpen(L"Lume/1.2.0 (Lyrics)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.handle || !WinHttpSetTimeouts(session.handle, 1500, 2000, 2000, 3500)) return {};
    Internet connection{WinHttpConnect(session.handle, L"music.163.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.handle) return {};
    Internet request{WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION;
    constexpr wchar_t headers[] = L"User-Agent: Mozilla/5.0\r\nReferer: https://music.163.com/\r\nAccept: application/json\r\n";
    if (!request.handle ||
        !WinHttpSetOption(request.handle, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSendRequest(request.handle, headers, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr)) return {};
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) || status != 200) return {};
    std::string body;
    std::array<char, 8192> chunk{};
    const auto deadline = GetTickCount64() + 6000;
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.handle, chunk.data(), static_cast<DWORD>(chunk.size()), &read)) return {};
        if (!read) break;
        if (body.size() + read > kMaxResponseBytes) return {};
        body.append(chunk.data(), read);
        if (GetTickCount64() > deadline) return {};
    }
    return body;
}

// Read only the most recent NetEase history row, never an older play of a
// same-named track. The client may lag the caption: an empty id is retried.
std::wstring HistorySongId(std::wstring_view title, std::wstring_view artist, double duration) {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &folder))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> release(folder, CoTaskMemFree);
    const auto path = (std::filesystem::path(folder) / LR"(Netease\CloudMusic\Library\webdb.dat)").u8string();
    sqlite3* db = nullptr;
    const int opened = sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()), &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> close(db, sqlite3_close);
    if (opened != SQLITE_OK || sqlite3_db_readonly(db, "main") != 1) return {};
    sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 128 * 1024);
    auto deadline = GetTickCount64() + 30;
    sqlite3_progress_handler(db, 1000, [](void* end) -> int {
        return GetTickCount64() >= *static_cast<ULONGLONG*>(end);
    }, &deadline);
    sqlite3_stmt* row = nullptr;
    constexpr auto sql = "SELECT jsonStr FROM historyTracks ORDER BY playtime DESC LIMIT 1";
    const int prepared = sqlite3_prepare_v2(db, sql, -1, &row, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> finalize(row, sqlite3_finalize);
    if (prepared != SQLITE_OK || sqlite3_step(row) != SQLITE_ROW || sqlite3_column_type(row, 0) != SQLITE_TEXT)
        return {};
    const auto* data = sqlite3_column_text(row, 0);
    const int size = sqlite3_column_bytes(row, 0);
    if (!data || size <= 0 || size > 64 * 1024) return {};
    const auto song = Json::parse(data, data + size, nullptr, false);
    if (!song.is_object()) return {};
    if (TitleKey(WideFromUtf8(JsonString(Field(song, "name")))) != TitleKey(title)) return {};
    const auto* artists = Field(song, "artists");
    if (!artists || !MatchArtistList(*artists, artist)) return {};
    if (duration > 0) {
        const auto* length = Field(song, "duration");
        if (!length || !length->is_number()) return {};
        const auto seconds = length->get<double>() / 1000.0;
        if (!(seconds > 0 && seconds <= music::kLyricsMaxSeconds)) return {};
        if (std::abs(seconds - duration) > kDurationToleranceSeconds) return {};
    }
    return JsonId(Field(song, "id"));
}

struct LyricOutcome {
    enum class Status { Found, Empty, Error };
    Status status = Status::Error;
    std::string lrc;
};

LyricOutcome FetchLyric(const std::wstring& id) {
    if (id.empty() || id.size() > 20 || id.find_first_not_of(L"0123456789") != std::wstring::npos) return {};
    const std::wstring path = L"/api/song/lyric?id=" + id + L"&lv=1&kv=1&tv=-1";
    const auto body = HttpGet(path);
    if (body.empty()) return {};
    const auto root = Json::parse(body, nullptr, false);
    if (!root.is_object()) return {};
    if (JsonFlag(root, "pureMusic") || JsonFlag(root, "nolyric")) return {LyricOutcome::Status::Empty, {}};
    if (const auto* code = Field(root, "code"); code && code->is_number_integer() && code->get<int>() != 200)
        return {};
    const auto* lrc = Field(root, "lrc");
    const auto* text = lrc ? Field(*lrc, "lyric") : nullptr;
    const auto lyric = JsonString(text);
    if (lyric.empty() || lyric.size() > music::kLyricsMaxFileBytes) return {LyricOutcome::Status::Empty, {}};
    return {LyricOutcome::Status::Found, std::string(lyric)};
}

struct IdLookup {
    std::wstring id;
    bool error = false;
};

// The public web search endpoint rate-limits aggressive clients (406); the PC
// cloud search endpoint answers the same query. This bypasses the client's
// history commit when the user has just switched tracks.
IdLookup SearchSongId(std::wstring_view title, std::wstring_view artist, double duration) {
    const auto titleUtf8 = Utf8FromWide(title);
    const auto artistUtf8 = Utf8FromWide(artist);
    if (titleUtf8.empty() || artistUtf8.empty()) return {};
    const std::string query = titleUtf8 + " " + artistUtf8;
    if (query.size() > 1024) return {};
    const std::wstring path = L"/api/cloudsearch/pc?s=" + PercentEncode(query) + L"&type=1&limit=8";
    const auto body = HttpGet(path);
    if (body.empty()) return {{}, true};
    const auto root = Json::parse(body, nullptr, false);
    if (!root.is_object()) return {{}, true};
    const auto* code = Field(root, "code");
    if (!code || !code->is_number_integer()) return {{}, true};
    if (code->get<int>() != 200) return {}; // Risk control is not worth retrying densely.
    const auto* result = Field(root, "result");
    const auto* songs = result ? Field(*result, "songs") : nullptr;
    if (!songs || !songs->is_array()) return {};
    const auto wantedTitle = TitleKey(title);
    std::wstring best;
    double bestDiff = 0;
    for (const auto& song : *songs) {
        if (!song.is_object()) continue;
        const auto name = WideFromUtf8(JsonString(Field(song, "name")));
        if (name.empty() || TitleKey(name) != wantedTitle) continue;
        const auto* artists = Field(song, "ar");
        if (!artists) artists = Field(song, "artists");
        if (!artists || !MatchArtistList(*artists, artist)) continue;
        std::wstring candidate = JsonId(Field(song, "id"));
        if (candidate.empty()) continue;
        double diff = 0;
        if (duration > 0) {
            const auto* length = Field(song, "dt");
            if (!length) length = Field(song, "duration");
            if (!length || !length->is_number()) continue;
            const double seconds = length->get<double>() / 1000.0;
            if (!(seconds > 0 && seconds <= music::kLyricsMaxSeconds)) continue;
            diff = std::abs(seconds - duration);
            if (diff > kDurationToleranceSeconds) continue;
        }
        if (best.empty() || diff < bestDiff) {
            bestDiff = diff;
            best = std::move(candidate);
        }
    }
    return {std::move(best), false};
}

std::string CacheKey(std::wstring_view title, std::wstring_view artist, double duration) {
    const auto seconds = (duration > 0 && std::isfinite(duration)) ? std::llround(duration) : 0;
    std::wstring key = TitleKey(title) + L"\n" + ArtistKey(artist) + L"\n" +
        std::to_wstring(static_cast<long long>(seconds));
    return Utf8FromWide(key);
}

dynamic_island::LyricCues EmptyCues() {
    return std::make_shared<const std::vector<dynamic_island::LyricCue>>();
}

struct FetchResult {
    bool retry = false;
    bool retrySearch = false;
    dynamic_island::LyricCues cues;
};

FetchResult Fetch(std::wstring_view title, std::wstring_view artist, double duration,
    std::string_view app, bool allowSearch) {
    if (!SamePlayerApp(app, "cloudmusic.exe")) return {false, false, EmptyCues()};
    auto id = HistorySongId(title, artist, duration);
    bool searchError = false;
    if (id.empty() && allowSearch) {
        auto found = SearchSongId(title, artist, duration);
        id = std::move(found.id);
        searchError = found.error;
    }
    if (id.empty()) return {true, searchError, {}};
    const auto lyric = FetchLyric(id);
    if (lyric.status == LyricOutcome::Status::Error) return {true, true, {}};
    if (lyric.status == LyricOutcome::Status::Empty || lyric.lrc.empty()) return {false, false, EmptyCues()};
    auto cues = LyricCuesFromLrc(lyric.lrc, duration);
    if (!cues || cues->empty()) return {false, false, EmptyCues()};
    return {false, false, std::move(cues)};
}

}  // namespace

dynamic_island::LyricCues LyricCuesFromLrc(std::string_view lrc, double duration) {
    auto empty = EmptyCues();
    if (lrc.empty() || lrc.size() > music::kLyricsMaxFileBytes) return empty;
    const auto parsed = music::ParseLrc(lrc, duration);
    if (!parsed.error.empty()) return empty;
    std::vector<dynamic_island::LyricCue> cues;
    cues.reserve(std::min<std::size_t>(parsed.lines.size(), music::kLyricsMaxLines));
    for (const auto& line : parsed.lines) {
        auto text = WideFromUtf8(line.fullText);
        if (text.empty()) continue;
        text = TrimWide(text);
        if (text.empty() || !std::isfinite(line.startTime) || line.startTime < 0 ||
            line.startTime > music::kLyricsMaxSeconds) continue;
        if (cues.size() >= music::kLyricsMaxLines) break;
        dynamic_island::LyricCue cue;
        cue.start = line.startTime;
        cue.text = std::move(text);
        cues.push_back(std::move(cue));
    }
    if (cues.empty()) return empty;
    const double total = (std::isfinite(duration) && duration > 0 && duration <= music::kLyricsMaxSeconds) ? duration : 0;
    for (std::size_t i = 0; i < cues.size(); ++i) {
        double end = 0;
        if (i + 1 < cues.size()) end = cues[i + 1].start > cues[i].start ? cues[i + 1].start : cues[i].start + 0.05;
        else end = total > cues[i].start ? total : cues[i].start + 8;
        cues[i].end = end;
    }
    return std::make_shared<const std::vector<dynamic_island::LyricCue>>(std::move(cues));
}

struct LyricsReader::Impl {
    struct Entry {
        bool ready = false;
        bool running = false;
        bool search = true;
        int attempts = 0;
        ULONGLONG retryAt = 0;
        dynamic_island::LyricCues cues;
    };
    struct Job {
        std::shared_ptr<Impl> owner;
        std::shared_ptr<Entry> entry;
        std::wstring title;
        std::wstring artist;
        double duration = 0;
        std::string app;
        bool search = true;

        static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context) {
            const std::unique_ptr<std::shared_ptr<Job>> holder(static_cast<std::shared_ptr<Job>*>(context));
            auto& job = **holder;
            FetchResult result{true, true, {}};
            try {
                result = Fetch(job.title, job.artist, job.duration, job.app, job.search);
            } catch (...) {
                result = {true, true, {}};
            }
            std::lock_guard<std::mutex> lock(job.owner->mutex);
            job.entry->running = false;
            if (result.retry) {
                job.entry->search = result.retrySearch;
                job.entry->attempts++;
                if (job.entry->attempts < kMaxAttempts) {
                    job.entry->retryAt = GetTickCount64() + RetryDelay(job.entry->attempts);
                    return;
                }
                result = {false, false, EmptyCues()};
            }
            job.entry->cues = std::move(result.cues);
            job.entry->ready = true;
        }
    };

    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<Entry>> entries;
};

LyricsReader::LyricsReader() : impl_(std::make_shared<Impl>()) {}
LyricsReader::~LyricsReader() = default;

dynamic_island::LyricCues LyricsReader::Read(std::wstring_view title, std::wstring_view artist,
    double duration, std::string_view app) {
    if (!impl_ || title.empty() || artist.empty() || title.size() > 512 || artist.size() > 512) return {};
    if (!SamePlayerApp(app, "cloudmusic.exe")) return {};
    if (!std::isfinite(duration) || duration < 0 || duration > music::kLyricsMaxSeconds) duration = 0;
    std::string key;
    try { key = CacheKey(title, artist, duration); } catch (...) { return {}; }
    if (key.empty()) return {};
    std::shared_ptr<Impl::Entry> entry;
    bool start = false;
    bool search = true;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        auto& entries = impl_->entries;
        if (entries.size() > 128) {
            for (auto it = entries.begin(); it != entries.end();) {
                if (it->second->ready) it = entries.erase(it);
                else ++it;
            }
        }
        const auto found = entries.find(key);
        if (found == entries.end()) {
            entry = std::make_shared<Impl::Entry>();
            entries.emplace(key, entry);
            start = true;
        } else {
            entry = found->second;
            if (entry->ready) return entry->cues;
            if (!entry->running && GetTickCount64() >= entry->retryAt) start = true;
        }
        if (start) {
            entry->running = true;
            search = entry->search;
        }
    }
    if (start) {
        auto job = std::make_shared<Impl::Job>();
        job->owner = impl_;
        job->entry = entry;
        job->title = std::wstring(title);
        job->artist = std::wstring(artist);
        job->duration = duration;
        job->app = std::string(app);
        job->search = search;
        auto context = std::make_unique<std::shared_ptr<Impl::Job>>(job);
        if (TrySubmitThreadpoolCallback(Impl::Job::Run, context.get(), nullptr)) context.release();
        else {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            entry->running = false;
            entry->search = true;
            entry->attempts++;
            if (entry->attempts < kMaxAttempts) entry->retryAt = GetTickCount64() + RetryDelay(entry->attempts);
            else { entry->cues = EmptyCues(); entry->ready = true; }
        }
    }
    return {};
}

}  // namespace lume::platform::windows
