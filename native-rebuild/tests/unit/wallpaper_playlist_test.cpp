#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "apps/settings-shell/wallpaper/wallpaper_playlist.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace lume::wallpaper;
using lume::remake::WallpaperController;
using lume::remake::WallpaperPlaylist;

void Expect(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class Predicate>
void Wait(Predicate ready, const char* message) {
    const auto until = GetTickCount64() + 5000;
    while (!ready()) {
        if (GetTickCount64() >= until) throw std::runtime_error(message);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

void Persistence(const fs::path& root) {
    WallpaperController controller;
    WallpaperPlaylist list(controller);
    list.Initialize(nullptr, root.u8string());
    auto prefs = list.Get();
    Expect(prefs.ids.empty() && prefs.mode == 0 && prefs.intervalSeconds == 300 && prefs.random &&
        prefs.fade && prefs.durationMs == 1500 && !fs::exists(root), "fresh defaults with no disk side effect");
    prefs.ids = {"a", "b", "c", "d", "e", "f", "g"};
    prefs.mode = 2;
    prefs.intervalSeconds = 86399;
    prefs.random = false;
    prefs.fade = false;
    prefs.durationMs = 3000;
    Expect(list.Save(prefs), "save seven ordered items");
    list.Initialize(nullptr, root.u8string());
    Expect(list.Get().ids == prefs.ids && list.Get().mode == 2 && list.Get().intervalSeconds == 86399 &&
        !list.Get().random && !list.Get().fade && list.Get().durationMs == 3000, "restore all preferences");
    auto bad = prefs;
    bad.ids.push_back("A");
    Expect(!list.Save(bad), "reject case insensitive duplicate");
    bad.ids.back() = "../bad";
    Expect(!list.Save(bad), "reject unsafe ID");
    bad = prefs;
    bad.intervalSeconds = 0;
    Expect(!list.Save(bad), "reject zero interval");
    bad = prefs;
    bad.intervalSeconds = 86400;
    Expect(!list.Save(bad), "reject interval above 23:59:59");
    bad = prefs;
    bad.durationMs = 3001;
    Expect(!list.Save(bad), "reject excessive transition");
    const auto tmp = root / "playlist.json.tmp";
    fs::create_directory(tmp);
    Expect(!list.Toggle("c") && list.Get().ids == prefs.ids, "failed write keeps the live list");
    fs::remove(tmp);
    list.Initialize(nullptr, root.u8string());
    Expect(list.Get().ids == prefs.ids && list.Toggle("c") && !list.Contains("c") &&
        list.Get().ids.size() == 6 && list.Get().ids[2] == "d", "remove unavailable item without reordering");
    const auto file = root / "playlist.json";
    const std::string legacy = R"({"version":1,"ids":["a","b"],"mode":2,"minutes":1,"fade":true,"durationMs":1300,"random":false})";
    std::ofstream(file, std::ios::binary) << legacy;
    list.Initialize(nullptr, root.u8string());
    auto migrated = list.Get();
    Expect(migrated.intervalSeconds == 60 && migrated.ids.size() == 2 && migrated.mode == 2 &&
        migrated.durationMs == 1300 && migrated.fade && !migrated.random && fs::file_size(file) == legacy.size(),
        "load legacy minutes without rewriting on startup");
    migrated.intervalSeconds = 317;
    Expect(list.Save(migrated), "save a non-minute interval");
    list.Initialize(nullptr, root.u8string());
    Expect(list.Get().intervalSeconds == 317 && list.Get().ids == migrated.ids && list.Get().mode == 2,
        "restore exact seconds and original playlist after migration");
    for (const std::string data : {"{\"ids\":[",
            R"({"version":1,"ids":["a"],"mode":0,"minutes":1440,"fade":true,"durationMs":0,"random":false})",
            R"({"version":2,"ids":["a"],"mode":0,"minutes":5,"fade":true,"durationMs":0,"random":false})",
            R"({"version":2,"ids":["a"],"mode":0,"intervalSeconds":0,"fade":true,"durationMs":0,"random":false})",
            R"({"version":3,"ids":["a"],"mode":0,"intervalSeconds":5,"fade":true,"durationMs":0,"random":false})"}) {
        std::ofstream(file, std::ios::binary) << data;
        list.Initialize(nullptr, root.u8string());
        Expect(list.Get().ids.empty() && !list.Save(prefs) && fs::file_size(file) == data.size(),
            "leave corrupt or newer preferences untouched");
    }
}

void SecondsTimer(const fs::path& area) {
    const auto root = (area / "timer").u8string();
    const auto instance = GetModuleHandleW(nullptr);
    const auto owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    Expect(owner != nullptr, "create private timer window");
    WallpaperController controller;
    Expect(controller.Initialize(instance, owner, root, {}), "timer profile");
    WallpaperPlaylist list(controller);
    list.Initialize(owner, root);
    auto settings = list.Get();
    settings.ids = {"absent"}; // No media to apply to the real desktop.
    settings.intervalSeconds = 1;
    const auto start = GetTickCount64();
    Expect(list.Save(settings), "schedule a one-second interval");
    list.Tick();
    Expect(!controller.HasWork(), "ignore a stale timer before the new deadline");
    const auto until = start + 4000;
    while (!controller.State().itemsVersion) {
        Expect(GetTickCount64() < until, "one-second timer did not request the local library");
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.hwnd == owner && msg.message == WM_TIMER && msg.wParam == WallpaperPlaylist::Timer) list.Tick();
            else DispatchMessageW(&msg);
        }
    }
    Expect(GetTickCount64() >= start + 1000 && !list.PlayNext(), "wait a full second and serialize reads");
    settings.mode = 2;
    Expect(list.Save(settings), "cancel automatic playback");
    list.Tick();
    list.DataChanged();
    Wait([&] { return !controller.HasWork(); }, "release timer operation");
    Expect(!controller.State().itemsVersion && !KillTimer(owner, WallpaperPlaylist::Timer), "manual mode disarms timer");
    list.Shutdown();
    controller.Shutdown();
    DestroyWindow(owner);
}

void LocalLibrary(const fs::path& area) {
    std::atomic<unsigned> network{0};
    WallpaperController controller([&](bool, const CatalogCursor&, const std::atomic<bool>&) {
        ++network;
        return CatalogResult{{}, "unexpected-network"};
    });
    const auto root = (area / "local").u8string();
    Expect(controller.Initialize(GetModuleHandleW(nullptr), nullptr, root, {}), "start isolated actor");
    WallpaperPlaylist list(controller);
    list.Initialize(nullptr, root);
    const auto& state = controller.State();
    Expect(controller.Open(true), "open library");
    Wait([&] { return state.itemsVersion && !controller.HasWork(); }, "read empty library");
    Expect(!list.Toggle("not-local") && !list.PlayNext(), "reject unknown wallpaper and empty rotation");
    const auto file = area / L"山.bmp";
    std::ofstream(file, std::ios::binary) << "BM";
    Expect(controller.Import({file.wstring()}), "import a local image");
    Wait([&] { return state.items.size() == 1 && !controller.HasWork(); }, "load imported item");
    const auto id = state.items.front().id;
    Expect(list.Toggle(id) && list.Contains(id), "add local item");
    auto prefs = list.Get();
    prefs.mode = 2;
    Expect(list.Save(prefs), "select manual mode");
    controller.Close();
    Wait([&] { return !controller.HasWork(); }, "close gallery");
    controller.ReleaseIdle();
    list.Initialize(nullptr, root);
    Expect(!state.itemsVersion && !controller.HasWork() && list.PlayNext(), "manual mode waits for request");
    const auto finish = [&] {
        Wait([&] { return state.itemsVersion != 0; }, "load hidden library");
        list.DataChanged();
        Wait([&] { return !controller.HasWork(); }, "finish hidden operation");
        controller.ReleaseIdle();
        Expect(!state.itemsVersion && state.items.empty() && !network, "release hidden projection without network");
    };
    finish();
    prefs.mode = 1;
    Expect(list.Save(prefs), "select startup mode");
    list.Initialize(nullptr, root);
    finish();
    Expect(list.Toggle(id) && !list.Contains(id) && !list.PlayNext(), "remove last item from hidden library");
    Expect(controller.Open(true), "reopen library");
    Wait([&] { return state.itemsVersion && !controller.HasWork(); }, "reread imported item");
    Expect(state.items.size() == 1 && state.items.front().id == id && !network,
        "removing a playlist entry does not delete the wallpaper");
}
}

int main() {
    const auto area = fs::current_path() / "wallpaper-playlist-fixture" /
        (std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    try {
        Expect(fs::create_directories(area), "create isolated test directory");
        Persistence(area / L"壁纸");
        SecondsTimer(area);
        LocalLibrary(area);
        fs::remove_all(area);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
