#include "platform/windows/dynamic_island/domestic_player.h"
#include "platform/windows/dynamic_island/media_timeline.h"
#include <limits>
#include <cstdlib>
#include <iostream>
#include <winsqlite/winsqlite3.h>

namespace {
using namespace lume::platform::windows;
void Check(bool ok, const char* why) {
    if (!ok) {
        std::cerr << "DOMESTIC_PLAYER_FAIL " << why << '\n';
        std::exit(1);
    }
}
void Track(std::string_view app, std::wstring_view text, std::wstring_view song, std::wstring_view singer) {
    const auto result = ParseDomesticTitle(app, text);
    Check(result && result->title == song && result->artist == singer, "unexpected song/artist order");
    Check(!result->audible && !StillCurrent(*result), "a title alone cannot confirm playback or a control target");
}
void Rotating(std::string_view app, const std::wstring& text, std::wstring_view song, std::wstring_view singer) {
    for (size_t i = 0; i < text.size(); ++i)
        Track(app, text.substr(i) + text.substr(0, i), song, singer);
}
void Bodian() {
    wchar_t folder[MAX_PATH]{}, database[MAX_PATH]{};
    const auto length = GetTempPathW(ARRAYSIZE(folder), folder);
    Check(length && length < ARRAYSIZE(folder) && GetTempFileNameW(folder, L"lbd", 0, database),
          "create isolated Bodian database");
    sqlite3* db = nullptr;
    Check(sqlite3_open16(database, &db) == SQLITE_OK, "open isolated Bodian database");
    const auto execute = [db](const char* sql) {
        Check(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "write fixture database");
    };
    execute(R"(CREATE TABLE hist_song(ord INTEGER, json TEXT);
        INSERT INTO hist_song VALUES(9,'{"name":"本次曲目","artist":"张三 / 李四","duration":191,"playtime":78}');
        INSERT INTO hist_song VALUES(1,'{"name":"旧曲","artist":"歌手","duration":7}');)");
    BodianHistory history;
    const auto scan = [&](bool audible, ULONGLONG started = 42) {
        std::vector<DomesticPlayer> players{
            {nullptr, 10, "bodian_pc.exe", {}, {}, audible, 0, started},
            {nullptr, 20, "qqmusic.exe", L"其他曲目", L"其他歌手", true}};
        history.Apply(players, database);
        Check(players.back().title == L"其他曲目" && players.back().audible, "other players remain independent");
        return players.front();
    };
    Check(scan(false).title.empty(), "silent Bodian startup does not expose old history");
    const auto first = scan(true);
    Check(first.title == L"本次曲目" && first.artist == L"张三 / 李四" && first.duration == 191,
          "read highest ord and duration seconds");
    execute(R"(INSERT INTO hist_song VALUES(10,'{"name":"下一首","artist":"歌手","duration":"205"}');)");
    const auto paused = scan(false);
    Check(!paused.audible && paused.title == first.title && paused.duration == 191, "pause keeps verified track");
    Check(scan(false, 43).title.empty(), "reused process id cannot inherit a paused track");
    const auto next = scan(true);
    Check(next.title == L"下一首" && next.duration == 205, "new playback reads the current row");
    std::vector<DomesticPlayer> closed;
    history.Apply(closed, database);
    Check(scan(false).title.empty(), "closed player clears the verified track");
    execute("BEGIN EXCLUSIVE");
    Check(scan(true).title.empty(), "busy history does not block the media worker");
    execute("ROLLBACK; INSERT INTO hist_song VALUES(11,'{invalid');");
    Check(scan(true).title.empty(), "bad latest row cannot revive an older track");
    Check(sqlite3_close(db) == SQLITE_OK && DeleteFileW(database), "no reader remains attached");
    Check(scan(true).title.empty() && GetFileAttributesW(database) == INVALID_FILE_ATTRIBUTES,
          "read-only reader never creates missing history");
}
}

int main() {
    using namespace lume::platform::windows;
    Bodian();
    Check(PlayerPriority("cloudmusic.exe", true, false, true) > PlayerPriority("msedge.exe", true, true, false) &&
          PlayerPriority("QQMusic.exe", true, false, false) > PlayerPriority("cloudmusic.exe", true, false, true) &&
          PlayerPriority("汽水音乐", true, false, false) > PlayerPriority("QQMusic.exe", false, true, false) &&
          PlayerPriority("kwmusic.exe", false, false, true) < PlayerPriority("msedge.exe", false, true, false),
          "prefer playing music and keep real sessions ahead of silent captions");
    const auto time = PlayerClocks(L" 01:30 | 03:00 ");
    Check(time.known && time.position == 90 && time.duration == 180 &&
          PlayerClocks(L"0:24 / 1:04:10").duration == 3850 &&
          PlayerClocks(L"00:00", L"03:00").known, "combined and split transport clocks");
    for (const auto* text : {L"03:01", L"03:99/04:00", L"00:00/00:00", L"04:00/03:00",
                              L"1:62:30/2:00:00", L"01:34/03:04/04:35", L"-2:34/4:00", L"1:00 剩余"})
        Check(!PlayerClocks(text).known, "malformed, reversed or unrelated clock rejected");
    Check(PlayerSliderValue(L"播放进度条", true, 0, 100, 50, time, 45) == 25 &&
          PlayerSliderValue(L"seek", true, 10, 190, 100, time, 120) == 130 &&
          PlayerSliderValue(L"歌曲进度", true, 0, 1, .5, time, 180) == 1,
          "percentage, shifted range and normalized sliders");
    Check(!PlayerSliderValue(L"音量", true, 0, 100, 50, time, 90) &&
          !PlayerSliderValue(L"下载进度", true, 0, 100, 50, time, 90) &&
          !PlayerSliderValue(L"seek", false, 0, 100, 50, time, 90) &&
          !PlayerSliderValue(L"seek", true, 0, 100, 70, time, 90) &&
          !PlayerSliderValue(L"seek", true, 0, 100, 50, time, std::numeric_limits<double>::infinity()),
          "volume, download, read-only, inconsistent and non-finite writes rejected");
    Check(ReadMediaTimeline(120, 24, 2, true, true, 1.5).position == 27 &&
          ReadMediaTimeline(120, 24, 2, true, false, 1.5).position == 24 &&
          !ReadMediaTimeline(120, 0, 0, false, true).known,
          "rate-aware projection without advancing pauses or default timestamps");
    Check(SamePlayerApp("QQ音乐", "qqmusic.exe") && SamePlayerApp("Soda Music", "sodamusic.exe") &&
          SamePlayerApp("Soda Music.exe", "汽水音乐") && SamePlayerApp("Bodian_PC.exe", "波点音乐") &&
          SamePlayerApp("Bodian.exe", "bodian_pc.exe") && SamePlayerApp("Tencent.BodianMusic.PC", "bodian_pc.exe") &&
          !IsDomesticApp("Soda Music Launcher.exe") && !IsDomesticApp("BodianLauncher.exe") &&
          !IsDomesticApp("QQ音乐启动器") && !ParseDomesticTitle("bodian_pc.exe", L"歌手 - 歌名"),
          "strict aliases, no launchers or invented caption order");
    Track("cloudmusic.exe", L"  测试歌曲 (Live) - 歌手 A / 歌手 B  ", L"测试歌曲 (Live)", L"歌手 A / 歌手 B");
    Track("QQMusic.exe", L"Song - Alternate Mix - A-Lin", L"Song - Alternate Mix", L"A-Lin");
    Track("WeSing.exe", L"全民K歌 - 长长的歌名 (翻唱)", L"长长的歌名 (翻唱)", L"");
    Rotating("KuGou.exe", L"酷狗音乐 歌手A、歌手B - 歌曲-现场版 - ", L"歌曲-现场版", L"歌手A、歌手B");
    Rotating("KwMusic.exe", L"酷我音乐 歌名 -歌手-", L"歌名", L"歌手");
    Rotating("KWMusic.exe", L"酷我音乐 半角-连字 - A-Lin - ", L"半角-连字", L"A-Lin");
    for (const auto* title : {L"", L"网易云音乐", L"MediaPlayer", L"桌面歌词 - 歌手", L"登录 - 网易云音乐",
                              L"网易云音乐 - 发现音乐", L"歌名 - ", L"歌名\n - 歌手", L"MediaPlayer1 - 歌手"})
        Check(!ParseDomesticTitle("cloudmusic.exe", title), "reject non-song or auxiliary titles");
    Check(!ParseDomesticTitle("QQMusic.exe", L"QQ音乐 - 设置") &&
          !ParseDomesticTitle("WeSing.exe", L"导航 - 全民K歌") &&
          !ParseDomesticTitle("SodaMusic.exe", L"汽水音乐") &&
          !ParseDomesticTitle("KuGou.exe", L"酷狗音乐 - 下载管理") &&
          !ParseDomesticTitle("kwmusic.exe", L"酷我音乐 -") &&
          !ParseDomesticTitle("kwservice.exe", L"酷我音乐 歌名 -歌手-") &&
          !ParseDomesticTitle("notQQMusic.exe", L"歌名 - 歌手"),
          "unknown, service, ambiguous and generic windows are not songs");
    Check(SamePlayerApp(R"(C:\Apps\CloudMusic.EXE)", "netease.cloudmusic_abcdefghijkl1!App") &&
          SamePlayerApp("com.tencent.QQMusic", "qqmusic.exe") &&
          SamePlayerApp("kwmusic.exe", "KuwoMusic") &&
          SamePlayerApp("sodamusic.exe", "汽水音乐") &&
          SamePlayerApp("KuGouMusic_abcdefghijkl1", "KuGou.exe") &&
          SamePlayerApp("WeSing", "wesing.exe"), "canonical executable, path and package ID aliases");
    Check(!SamePlayerApp("QQ.exe", "qqmusic.exe") && !SamePlayerApp("qqmusic.exe", "QQMusicHelper.exe") &&
          !SamePlayerApp("QQMusic.exe", "QQMusic_browser.exe") && !IsDomesticApp("KwService.exe") &&
          !IsDomesticApp(R"(C:\CloudMusic.exe\Tool.exe)") && !IsDomesticApp("CloudMusic.exe.bak") &&
          !IsDomesticApp("QQMusic_Setup") && !SamePlayerApp("", "") &&
          !SamePlayerApp("QQMusic.exe", "CloudMusic.exe"), "identity matching is not a substring search");
    const auto canonical = ParseDomesticTitle("Tencent.QQMusic_abcdefghijkl1!App", L"歌 - 歌手");
    Check(canonical && canonical->app == "qqmusic.exe", "result uses canonical executable name");
    std::cout << "DOMESTIC_PLAYER_PASS\n";
}
