#include "platform/windows/dynamic_island/domestic_player.h"
#include "vendor/nlohmann/json.hpp"
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winsqlite/winsqlite3.h>
#include <wrl/client.h>
#include <algorithm>
#include <charconv>
#include <cwchar>
#include <filesystem>
#include <map>
#include <memory>
#include <utility>

namespace lume::platform::windows {
namespace {
using Microsoft::WRL::ComPtr;
using View = std::wstring_view;
enum class App { Unknown, Cloud, QQ, KuGou, KuWo, Soda, WeSing, Bodian };
struct PlayerName {
    App app;
    const char* exe;
    const wchar_t* image;
    const wchar_t* brand;
};
constexpr PlayerName names[] = {
    {App::Cloud, "cloudmusic.exe", L"cloudmusic.exe", L"网易云音乐"},
    {App::QQ, "qqmusic.exe", L"qqmusic.exe", L"QQ音乐"},
    {App::KuGou, "kugou.exe", L"kugou.exe", L"酷狗音乐"},
    {App::KuWo, "kwmusic.exe", L"kwmusic.exe", L"酷我音乐"},
    {App::Soda, "sodamusic.exe", L"sodamusic.exe", L"汽水音乐"},
    {App::WeSing, "wesing.exe", L"wesing.exe", L"全民K歌"},
    {App::Bodian, "bodian_pc.exe", L"bodian_pc.exe", L"波点音乐"},
};

bool Equal(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : static_cast<int>(c); };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [&](char x, char y) { return lower(x) == lower(y); });
}

// A SMTC source may be a path, a desktop app ID or a package family plus
// !Application. Compare complete product components, never a substring of QQ.
const PlayerName* Identify(std::string_view source) {
    if (source.empty() || source.find('\0') != source.npos) return nullptr;
    source.remove_prefix(source.find_last_of("\\/") + 1);
    const auto direct = [](std::string_view token) -> const PlayerName* {
        for (const auto& player : names) {
            const std::string_view file = player.exe;
            if (Equal(token, file) || Equal(token, file.substr(0, file.size() - 4)) ||
                (player.app == App::Cloud && Equal(token, "NeteaseMusic")) ||
                (player.app == App::QQ && Equal(token, "QQ音乐")) ||
                (player.app == App::KuWo && Equal(token, "KuwoMusic")) ||
                (player.app == App::KuGou && Equal(token, "KuGouMusic")) ||
                (player.app == App::Soda && (Equal(token, "QishuiMusic") || token == "汽水音乐" ||
                    Equal(token, "Soda Music") || Equal(token, "Soda Music.exe"))) ||
                (player.app == App::Bodian && (Equal(token, "Bodian") || Equal(token, "Bodian.exe") ||
                    Equal(token, "Tencent.BodianMusic.PC") || token == "波点音乐")))
                return &player;
        }
        return nullptr;
    };
    if (auto* app = direct(source)) return app;
    const auto bang = source.find('!');
    const auto family = source.substr(0, bang);
    const auto suffix = family.rfind('_');
    const auto name = (bang != source.npos || (suffix != family.npos && family.size() - suffix == 14))
        ? family.substr(0, suffix) : family;
    if (auto* app = direct(name.substr(name.find_last_of('.') + 1))) return app;
    if (bang != source.npos) return direct(source.substr(bang + 1));
    return nullptr;
}

View Trim(View text) {
    constexpr View blanks = L" \t\u00a0\u3000";
    const auto start = text.find_first_not_of(blanks);
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(blanks) - start + 1);
}

bool Metadata(View part) {
    if (part.empty() || part.size() > 512 || part == L"-" || part.find(L"MediaPlayer") != part.npos ||
        part == L"QQMusic" || part == L"CloudMusic" || part == L"SodaMusic") return false;
    for (const auto& product : names) if (part == product.brand) return false;
    for (View helper : {L"桌面歌词", L"歌词设置", L"检查更新", L"软件更新", L"用户登录", L"登录",
                        L"播放器设置", L"设置", L"下载管理", L"迷你模式", L"播放列表", L"系统消息"})
        if (part == helper) return false;
    return true;
}

// The two legacy players rotate the entire caption, sometimes splitting
// even their own brand across the end. Require its unique circular delimiter.
bool Rolling(const PlayerName& product, View caption, DomesticPlayer& result) {
    const View brand = product.brand;
    if (caption.size() <= brand.size() + 3 || caption.find(L"桌面歌词") != caption.npos) return false;
    std::wstring ring(caption);
    ring.append(caption);
    const auto start = ring.find(brand);
    if (start >= caption.size() || ring.find(brand, start + 1) < caption.size()) return false;
    auto text = Trim(View(ring).substr(start + brand.size(), caption.size() - brand.size()));
    if (text.empty() || text.back() != L'-') return false;
    text = Trim(text.substr(0, text.size() - 1));
    const auto split = text.find(L" -");
    if (split == text.npos || text.find(L" -", split + 2) != text.npos) return false;
    auto first = Trim(text.substr(0, split)), second = Trim(text.substr(split + 2));
    if (!Metadata(first) || !Metadata(second)) return false;
    if (product.app == App::KuGou) std::swap(first, second);
    result.title = first;
    result.artist = second;
    return true;
}

struct Process {
    const PlayerName* player;
    DWORD parent;
    bool service;
    std::wstring directory;
    ULONGLONG started;
};
using Processes = std::map<DWORD, Process>;

const PlayerName* Image(const wchar_t* file, bool service) {
    for (const auto& entry : names)
        if (!_wcsicmp(file, entry.image) || (entry.app == App::Soda && !_wcsicmp(file, L"Soda Music.exe")) ||
            (entry.app == App::Bodian && !_wcsicmp(file, L"Bodian.exe")) ||
            (service && entry.app == App::KuWo && !_wcsicmp(file, L"KwService.exe")))
            return &entry;
    return nullptr;
}

std::wstring ProcessImage(DWORD pid, ULONGLONG* started = nullptr) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[4096]{};
    DWORD length = ARRAYSIZE(path);
    const bool read = QueryFullProcessImageNameW(process, 0, path, &length) != FALSE;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (started && GetProcessTimes(process, &created, &exited, &kernel, &user))
        *started = (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    CloseHandle(process);
    return read ? std::wstring(path, length) : std::wstring{};
}

Processes FindPlayers() {
    Processes result;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return result;
    const std::unique_ptr<void, decltype(&CloseHandle)> handle(snapshot, CloseHandle);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot, &entry)) return result;
    do {
        const auto* player = Image(entry.szExeFile, true);
        if (!player) continue;
        ULONGLONG started = 0;
        const auto path = ProcessImage(entry.th32ProcessID, &started);
        const auto slash = path.find_last_of(L'\\');
        if (slash == path.npos || _wcsicmp(entry.szExeFile, path.c_str() + slash + 1)) continue;
        result.emplace(entry.th32ProcessID, Process{player, entry.th32ParentProcessID,
                       _wcsicmp(entry.szExeFile, L"KwService.exe") == 0, path.substr(0, slash), started});
    } while (Process32NextW(snapshot, &entry));
    return result;
}

std::wstring Caption(HWND window) {
    wchar_t text[1026]{};
    const int length = GetWindowTextW(window, text, ARRAYSIZE(text));
    return length > 0 && length <= 1024 ? std::wstring(text, length) : std::wstring{};
}

bool IsMain(HWND window) {
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) ||
        (GetWindow(window, GW_OWNER) && !(style & WS_EX_APPWINDOW))) return false;
    wchar_t name[128]{};
    if (!GetClassNameW(window, name, ARRAYSIZE(name))) return false;
    for (const auto* helper : {L"#32770", L"tooltips_class32", L"Chrome_WidgetWin_0",
                               L"Static", L"IME", L"MSCTFIME UI", L"MediaPlayer", L"QQMusic_Daemon_Wnd",
                               L"icon", L"DesktopLyrics"})
        if (!_wcsicmp(name, helper)) return false;
    if (View(name).find(L"MediaPlayer SMTC window") == 0) return false;
    RECT bounds{};
    return IsIconic(window) || (GetWindowRect(window, &bounds) &&
           bounds.right - bounds.left >= 120 && bounds.bottom - bounds.top >= 32);
}

struct Windows {
    const Processes& processes;
    std::vector<DomesticPlayer> results;
    static BOOL CALLBACK Collect(HWND window, LPARAM data) noexcept {
        try {
            auto& self = *reinterpret_cast<Windows*>(data);
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            const auto process = self.processes.find(pid);
            if (process == self.processes.end() || process->second.service || !IsMain(window)) return TRUE;
            // A minimized or tray-hidden player can keep reporting its track.
            // Never request the title of a non-player window.
            const auto& product = *process->second.player;
            const auto text = Caption(window);
            auto parsed = ParseDomesticTitle(product.exe, text);
            if (!parsed && ((product.app == App::Soda && (Trim(text) == product.brand || Trim(text).empty() ||
                    Trim(text) == L"Soda Music" || Trim(text) == L"SodaMusic")) ||
                    (product.app == App::Bodian && text.find(L"桌面歌词") == text.npos))) {
                parsed.emplace();
                parsed->app = product.exe;
            }
            if (!parsed) return TRUE;
            parsed->window = window;
            parsed->pid = pid;
            parsed->processStarted = process->second.started;
            self.results.push_back(std::move(*parsed));
            return TRUE;
        } catch (...) { return FALSE; }
    }
};

// Prefer a session's exact window process, then its application parent.
// A separate renderer (or KwService) can be associated only when exactly
// one instance of that installed player is represented on this desktop.
void MarkAudible(DWORD pid, const Processes& processes, std::vector<DomesticPlayer>& players) {
    const auto& audio = processes.at(pid);
    DWORD match = std::any_of(players.begin(), players.end(), [pid](const auto& p) { return p.pid == pid; }) ? pid : 0;
    if (audio.player->app == App::Bodian && !match) return;
    bool ambiguous = false;
    for (const auto& player : players) {
        if (match == pid) break;
        const auto& owner = processes.at(player.pid);
        if (audio.player != owner.player || _wcsicmp(audio.directory.c_str(), owner.directory.c_str())) continue;
        if (audio.parent == player.pid) { match = player.pid; ambiguous = false; break; }
        if (match && match != player.pid) ambiguous = true;
        match = player.pid;
    }
    if (!match || ambiguous) return;
    for (auto& player : players) if (player.pid == match) player.audible = true;
}

void Measure(const Processes& processes, std::vector<DomesticPlayer>& players) {
    ComPtr<IMMDeviceEnumerator> audio;
    ComPtr<IMMDeviceCollection> outputs;
    UINT count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&audio))) ||
        FAILED(audio->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs)) ||
        FAILED(outputs->GetCount(&count))) return;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        int size = 0;
        if (FAILED(outputs->Item(i, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                    reinterpret_cast<void**>(manager.GetAddressOf()))) ||
            FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&size))) continue;
        for (int j = 0; j < size; ++j) {
            ComPtr<IAudioSessionControl> control;
            ComPtr<IAudioSessionControl2> identity;
            ComPtr<IAudioMeterInformation> meter;
            DWORD pid = 0;
            AudioSessionState state{};
            float peak = 0;
            if (FAILED(sessions->GetSession(j, &control)) || FAILED(control.As(&identity)) ||
                identity->GetProcessId(&pid) != S_OK || !processes.count(pid) ||
                FAILED(control->GetState(&state)) || state != AudioSessionStateActive ||
                FAILED(control.As(&meter)) || FAILED(meter->GetPeakValue(&peak)) || !(peak > .00001f)) continue;
            MarkAudible(pid, processes, players);
        }
    }
}

std::wstring BodianDatabase() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &local))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(local, CoTaskMemFree);
    return std::wstring(local) + LR"(\cn.wenyu.bodian\bodian_pc\database\songDB.db)";
}

std::wstring SongText(const nlohmann::json& song, const char* key) {
    const auto value = song.find(key);
    if (value == song.end() || !value->is_string()) return {};
    const auto& text = value->get_ref<const std::string&>();
    if (text.empty() || text.size() > 2048 || text.find_first_of("\r\n\0", 0, 3) != text.npos) return {};
    wchar_t wide[512]{};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                          static_cast<int>(text.size()), wide, ARRAYSIZE(wide));
    return std::wstring(Trim(View(wide, count)));
}

bool ReadBodian(const std::wstring& database, DomesticPlayer& player) {
    if (database.empty()) return false;
    sqlite3* db = nullptr;
    const auto path = std::filesystem::path(database).u8string();
    const int opened = sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> close(db, sqlite3_close);
    if (opened != SQLITE_OK || sqlite3_db_readonly(db, "main") != 1) return false;
    // Don't wait for the player's writer or let an unindexed history monopolize the media worker.
    sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 128 * 1024);
    auto deadline = GetTickCount64() + 25;
    sqlite3_progress_handler(db, 1000, [](void* end) -> int {
        return GetTickCount64() >= *static_cast<ULONGLONG*>(end);
    }, &deadline);
    sqlite3_stmt* row = nullptr;
    constexpr auto sql = "SELECT json FROM hist_song ORDER BY ord DESC LIMIT 1";
    const int prepared = sqlite3_prepare_v2(db, sql, -1, &row, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> finalize(row, sqlite3_finalize);
    if (prepared != SQLITE_OK || sqlite3_step(row) != SQLITE_ROW || sqlite3_column_type(row, 0) != SQLITE_TEXT)
        return false;
    const auto* text = sqlite3_column_text(row, 0);
    const int size = sqlite3_column_bytes(row, 0);
    if (!text || size <= 0 || size > 64 * 1024) return false;
    const auto song = nlohmann::json::parse(text, text + size, nullptr, false);
    if (!song.is_object()) return false;
    auto title = SongText(song, "name"), artist = SongText(song, "artist");
    if (!Metadata(title) || !Metadata(artist)) return false;
    const auto duration = song.find("duration");
    double seconds = 0;
    if (duration != song.end() && duration->is_number()) seconds = duration->get<double>();
    else if (duration != song.end() && duration->is_string()) {
        const auto& raw = duration->get_ref<const std::string&>();
        const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), seconds);
        if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size()) seconds = 0;
    }
    player.title = std::move(title);
    player.artist = std::move(artist);
    player.duration = seconds > 0 && seconds <= 86400 ? seconds : 0;
    return true;
}
}

bool IsDomesticApp(std::string_view app) { return Identify(app) != nullptr; }

int PlayerPriority(std::string_view app, bool playing, bool current, bool windowOnly) {
    if (windowOnly && !playing) return 0;
    return 1 + (playing ? 8 : 0) + (IsDomesticApp(app) ? 4 : 0) +
        (!windowOnly ? 2 : 0) + (current ? 1 : 0);
}

bool SamePlayerApp(std::string_view a, std::string_view b) {
    if (a.empty() || b.empty()) return false;
    if (Equal(a, b)) return true;
    const auto* player = Identify(a);
    return player && player == Identify(b);
}

std::optional<DomesticPlayer> ParseDomesticTitle(std::string_view app, std::wstring_view caption) {
    const auto* player = Identify(app);
    if (!player || caption.empty() || caption.size() > 1024 || caption.find(L"桌面歌词") != caption.npos ||
        caption.find_first_of(L"\r\n") != caption.npos || caption.find(L'\0') != caption.npos) return {};
    DomesticPlayer result;
    result.app = player->exe;
    if (player->app == App::Bodian) return {}; // No verified caption order.
    if (player->app == App::KuGou || player->app == App::KuWo)
        return Rolling(*player, caption, result) ? std::optional<DomesticPlayer>(std::move(result)) : std::nullopt;
    auto text = Trim(caption);
    if (player->app == App::WeSing) {
        constexpr View prefix = L"全民K歌 - ";
        if (text.substr(0, prefix.size()) != prefix) return {};
        text = Trim(text.substr(prefix.size()));
        if (!Metadata(text)) return {};
        result.title = text;
        return result;
    }
    const auto separator = text.rfind(L" - ");
    if (separator == text.npos) return {};
    const auto title = Trim(text.substr(0, separator)), artist = Trim(text.substr(separator + 3));
    if (!Metadata(title) || !Metadata(artist)) return {};
    result.title = title;
    result.artist = artist;
    return result;
}

bool StillCurrent(const DomesticPlayer& player) {
    DWORD pid = 0;
    if (!player.window || !player.pid || !GetWindowThreadProcessId(player.window, &pid) ||
        pid != player.pid || !IsMain(player.window)) return false;
    const auto* app = Identify(player.app);
    ULONGLONG started = 0;
    const auto path = ProcessImage(pid, player.processStarted ? &started : nullptr);
    const auto slash = path.find_last_of(L'\\');
    if (!app || slash == path.npos || Image(path.c_str() + slash + 1, false) != app) return false;
    if (player.processStarted && started != player.processStarted) return false;
    const auto caption = Caption(player.window);
    if (app->app == App::Bodian) return started && started == player.processStarted &&
        caption.find(L"桌面歌词") == caption.npos;
    if (app->app == App::Soda && (Trim(caption) == app->brand || Trim(caption).empty() ||
        Trim(caption) == L"Soda Music" || Trim(caption) == L"SodaMusic")) return true;
    const auto current = ParseDomesticTitle(player.app, caption);
    return current && current->title == player.title && (player.artist.empty() || current->artist == player.artist);
}

void BodianHistory::Apply(std::vector<DomesticPlayer>& players, const std::wstring& database) {
    DomesticPlayer* active = nullptr;
    for (auto& player : players) {
        if (player.app != "bodian_pc.exe") continue;
        if (active && active->pid != player.pid) {
            confirmed_.reset();
            return; // No per-instance identity in the shared history.
        }
        if (!active) active = &player;
    }
    if (!active || !active->pid || !active->processStarted) {
        confirmed_.reset();
        return;
    }
    if (confirmed_ && (confirmed_->pid != active->pid || confirmed_->processStarted != active->processStarted))
        confirmed_.reset();
    if (active->audible) {
        confirmed_.reset();
        try {
            if (ReadBodian(database.empty() ? BodianDatabase() : database, *active)) confirmed_ = *active;
        } catch (...) {} // A missing or incompatible local cache must not interrupt other players.
    } else if (confirmed_) {
        active->title = confirmed_->title;
        active->artist = confirmed_->artist;
        active->duration = confirmed_->duration;
    }
}

std::vector<DomesticPlayer> DomesticPlayers::Scan() {
    const auto processes = FindPlayers();
    Windows scan{processes, {}};
    if (!processes.empty() && !EnumWindows(Windows::Collect, reinterpret_cast<LPARAM>(&scan))) scan.results.clear();
    if (!scan.results.empty()) Measure(processes, scan.results);
    bodian_.Apply(scan.results);
    return std::move(scan.results);
}
}
