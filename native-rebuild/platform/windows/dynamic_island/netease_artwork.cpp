#include "platform/windows/dynamic_island/netease_artwork.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <string>
#include <utility>

namespace lume::platform::windows {
namespace {
using Bytes = std::vector<std::uint8_t>;
using Json = nlohmann::json;
using Text = std::wstring_view;

std::wstring Wide(const Json& value) {
    if (!value.is_string()) return {};
    const auto& text = value.get_ref<const std::string&>();
    if (text.empty() || text.size() > 2048 || text.find('\0') != text.npos) return {};
    wchar_t buffer[1024];
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), buffer, ARRAYSIZE(buffer));
    return std::wstring(buffer, count);
}

bool MatchArtists(const Json& artists, Text artist) {
    if (!artists.is_array() || artists.empty() || artists.size() > 32) return false;
    for (const auto& item : artists) {
        const auto name = Wide(item.at("name"));
        if (name.empty() || artist.substr(0, name.size()) != name) return false;
        artist.remove_prefix(name.size());
        if (&item != &artists.back()) {
            const auto end = artist.find_first_not_of(L" /、,，;&");
            if (!end || end == artist.npos) return false;
            artist.remove_prefix(end);
        }
    }
    return artist.empty();
}

// Read only the last track, never pick a similar name from an older play.
// The client may update the caption before writing this row: retry later.
std::wstring CoverUrl(Text title, Text artist, double& duration) {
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
    if (!song.is_object() || Wide(song.at("name")) != title || !MatchArtists(song.at("artists"), artist)) return {};
    const auto seconds = song.at("duration").get<double>() / 1000.0;
    if (!(seconds > 0 && seconds <= 86400) || (duration > 0 && std::abs(seconds - duration) > 1.5)) return {};
    duration = seconds;
    return Wide(song.at("album").at("picUrl"));
}

struct Internet {
    HINTERNET handle;
    ~Internet() { if (handle) WinHttpCloseHandle(handle); }
};

Bytes Download(Text url) {
    // webdb often stores HTTP URLs. Only request the public image over HTTPS,
    // never forward arbitrary hosts, query data, credentials or redirects.
    if (url.substr(0, 7) == L"http://") url.remove_prefix(7);
    else if (url.substr(0, 8) == L"https://") url.remove_prefix(8);
    else return {};
    const auto slash = url.find(L'/');
    if (slash == url.npos) return {};
    const auto host = std::wstring(url.substr(0, slash));
    if (host != L"p1.music.126.net" && host != L"p2.music.126.net" &&
        host != L"p3.music.126.net" && host != L"p4.music.126.net") return {};
    auto path = url.substr(slash);
    path = path.substr(0, path.find(L'?'));
    if (path.size() > 256 || path.size() < 6 || path.find(L"..") != path.npos ||
        path.find_first_not_of(L"/abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-=.") != path.npos)
        return {};
    const auto resource = std::wstring(path) + L"?param=256y256";
    Internet session{WinHttpOpen(L"Lume/1.2.0 (Artwork)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.handle || !WinHttpSetTimeouts(session.handle, 1200, 1800, 2000, 3500)) return {};
    Internet connection{WinHttpConnect(session.handle, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.handle) return {};
    Internet request{WinHttpOpenRequest(connection.handle, L"GET", resource.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION;
    if (!request.handle ||
        !WinHttpSetOption(request.handle, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr)) return {};
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) || status != 200) return {};
    Bytes result;
    std::array<std::uint8_t, 8192> chunk{};
    const auto deadline = GetTickCount64() + 5000;
    for (;;) {
        DWORD received = 0;
        if (GetTickCount64() >= deadline ||
            !WinHttpReadData(request.handle, chunk.data(), static_cast<DWORD>(chunk.size()), &received) ||
            result.size() + received > 512 * 1024) return {};
        if (!received) break;
        result.insert(result.end(), chunk.begin(), chunk.begin() + received);
    }
    if (result.size() < 16) return {};
    const bool jpeg = result[0] == 0xff && result[1] == 0xd8 && result[2] == 0xff &&
        result[result.size() - 2] == 0xff && result.back() == 0xd9;
    constexpr std::uint8_t png[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    if (!jpeg && !std::equal(std::begin(png), std::end(png), result.begin())) return {};
    return result;
}

Bytes Lookup(Text title, Text artist, double& duration) noexcept {
    if (title.empty() || artist.empty() || !std::isfinite(duration) || duration < 0) return {};
    try { return Download(CoverUrl(title, artist, duration)); }
    catch (...) { return {}; } // Missing or changed client schema.
}
}

Bytes NeteaseArtwork(Text title, Text artist, double duration) {
    return Lookup(title, artist, duration);
}

struct NeteaseArtworkReader::Request {
    std::wstring title, artist;
    double duration = 0;
    Bytes result;
    ULONGLONG retry = 0;
    std::atomic<bool> ready{false};

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context) {
        std::unique_ptr<std::shared_ptr<Request>> owner(static_cast<std::shared_ptr<Request>*>(context));
        auto& job = **owner;
        job.result = Lookup(job.title, job.artist, job.duration);
        job.ready.store(true, std::memory_order_release);
    }
};

Bytes NeteaseArtworkReader::Read(Text title, Text artist, double duration) {
    if (title.empty() || artist.empty()) return {};
    bool retry = false;
    if (pending_) {
        if (!pending_->ready.load(std::memory_order_acquire)) return {};
        if (pending_->title == title && pending_->artist == artist &&
            (!duration || !pending_->duration || std::abs(pending_->duration - duration) <= 1.5)) {
            if (!pending_->result.empty()) return std::move(std::exchange(pending_, {})->result);
            if (GetTickCount64() < pending_->retry) return {};
            retry = true;
        }
    }
    auto job = std::make_shared<Request>();
    job->title = title;
    job->artist = artist;
    job->duration = duration;
    job->retry = GetTickCount64() + (retry ? 30000 : 2000);
    auto context = std::make_unique<std::shared_ptr<Request>>(job);
    if (TrySubmitThreadpoolCallback(Request::Run, context.get(), nullptr)) context.release();
    else job->ready.store(true);
    pending_ = std::move(job);
    return {};
}
}
