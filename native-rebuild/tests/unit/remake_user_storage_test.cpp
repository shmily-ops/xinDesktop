#include "apps/settings-shell/user_storage.h"
#include "vendor/nlohmann/json.hpp"

#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using lume::remake::UserStorage;

void Expect(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void Put(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    Expect(static_cast<bool>(out), "write isolated fixture");
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    Expect(static_cast<bool>(in), "open fixture file");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

struct Profile {
    fs::path program, local;
    explicit Profile(const fs::path& area) : program(area / L"实际安装"), local(area / "user" / "LumeRemake") {
        fs::create_directories(program);
        fs::create_directories(local);
    }
    void Start(UserStorage& storage) const {
        Expect(storage.Initialize(program, local), "initialize isolated user storage");
    }
};

void PreviewAndMoves(const fs::path& area) {
    const Profile profile(area);
    const auto data = profile.program / "Data", wallpapers = profile.program / "Wallpapers";
    const auto preview = profile.local / "Settings", library = preview / "Wallpapers";
    const auto setting = fs::path("Widgets") / L"测试.txt";
    const auto movie = fs::path("media") / "import.mp4";
    const std::string bytes("video\0fixture", 13);
    Put(data / "original.txt", "1.1.7 settings");
    Put(wallpapers / movie, "1.1.7 movie");
    Put(preview / setting, "preview setting");
    Put(preview / "Cursors" / "preview.bin", "cursor");
    Put(preview / "native-taskbar-runtime" / "preview.bin", "runtime");
    Put(preview / "account-storage.json", R"({"version":1,"root":"unused"})");
    Put(library / movie, bytes);
    Put(library / "frames" / "display-1-100.jpg", "active Windows wallpaper");
    fs::path settings, media;
    {
        UserStorage storage;
        profile.Start(storage);
        settings = storage.Directory(false);
        media = storage.Directory(true);
        Expect(settings.parent_path() == data && media.parent_path() == wallpapers &&
               !settings.filename().empty() && settings.filename() == media.filename(),
               "both libraries use a user-specific child of this installation");
        Expect(Read(settings / setting) == "preview setting" && Read(media / movie) == bytes,
               "settings and wallpaper media are seeded separately");
        Expect(!fs::exists(settings / "Wallpapers") && !fs::exists(settings / "Cursors") &&
               !fs::exists(settings / "native-taskbar-runtime") && !fs::exists(settings / "account-storage.json") &&
               !fs::exists(media / "frames"), "keep the identity marker, runtime and Windows frames out of moved data");
        Expect(!fs::exists(settings / "original.txt") && Read(library / movie) == bytes &&
               Read(preview / setting) == "preview setting", "copy the preview without claiming or removing old files");
        Put(settings / setting, "updated before exit");
        Put(preview / "late.txt", "do not import");
        Put(media / movie, "new media");
    }
    UserStorage restarted;
    profile.Start(restarted);
    Expect(restarted.Directory(false) == settings && restarted.Directory(true) == media &&
           !fs::exists(settings / "late.txt") && Read(settings / setting) == "updated before exit" &&
           Read(media / movie) == "new media" && Read(data / "original.txt") == "1.1.7 settings" &&
           Read(wallpapers / movie) == "1.1.7 movie" && Read(preview / setting) == "preview setting" &&
           Read(library / movie) == bytes && Read(library / "frames" / "display-1-100.jpg") == "active Windows wallpaper",
           "relaunch uses the two active stores and leaves originals and Windows frames intact");
}

void OccupiedDestination(const fs::path& area) {
    const Profile profile(area);
    const auto parent = area / "target";
    UserStorage initial;
    profile.Start(initial);
    const auto source = initial.Directory(true);
    Put(source / "media" / "sample.jpg", "active");
    const auto target = parent / "Wallpapers" / source.filename();
    Put(target / "media" / "sample.jpg", "unrelated");
    UserStorage restarted;
    Expect(restarted.Initialize(parent,profile.local) && restarted.Directory(true) == source &&
           restarted.Directory(false).parent_path() == parent / "Data" &&
           Read(source / "media" / "sample.jpg") == "active" && Read(target / "media" / "sample.jpg") == "unrelated",
           "do not overwrite existing wallpaper media after moving the program");
}

void BlockedInstallation(const fs::path& area) {
    const Profile profile(area);
    Put(profile.program / "Data", "occupied");
    Put(profile.program / "Wallpapers", "occupied");
    UserStorage storage;
    profile.Start(storage);
    for (const bool wallpapers : {false, true}) {
        const auto folder = storage.Directory(wallpapers);
        const auto relative = folder.lexically_relative(profile.local);
        Expect(!relative.empty() && !relative.is_absolute() && *relative.begin() != "..",
               "unwritable installation falls back inside this user's private area");
        Put(folder / "probe.txt", wallpapers ? "media" : "settings");
    }
    Expect(Read(storage.Directory(false) / "probe.txt") == "settings" &&
           Read(storage.Directory(true) / "probe.txt") == "media" &&
           Read(profile.program / "Data") == "occupied" && Read(profile.program / "Wallpapers") == "occupied",
           "fallback locations are writable, separate, and preserve both obstructions");
}

void FollowInstallation(const fs::path& area) {
    const Profile profile(area);
    const auto previous = profile.local / "Settings" / "dock.json";
    Put(previous,"untouched previous settings");
    UserStorage initial;
    Expect(initial.Initialize(profile.program,profile.local,false) &&
           fs::is_empty(initial.Directory(false)) && fs::is_empty(initial.Directory(true)),
           "an explicit fresh profile leaves previous settings in place");
    Put(initial.Directory(true) / "media" / "kept.jpg","wallpaper");
    const auto next = area / L"另一处安装";
    fs::create_directory(next);
    UserStorage relocated;
    Expect(relocated.Initialize(next,profile.local) &&
           relocated.Directory(false).parent_path() == next / "Data" &&
           relocated.Directory(true).parent_path() == next / "Wallpapers" &&
           fs::is_empty(relocated.Directory(false)) &&
           Read(relocated.Directory(true) / "media" / "kept.jpg") == "wallpaper" &&
           Read(previous) == "untouched previous settings",
           "automatic locations follow the executable, without resurrecting a preview");
}

void OriginalCustomLocations(const fs::path& area) {
    const Profile profile(area);
    const auto data = area / L"以前的资料", media = area / L"视频与图片";
    Put(data / "dock.json", "original settings");
    Put(media / "media" / "old.jpg", "original wallpaper");
    unsigned reads[2]{};
    const auto lookup = [&](bool wallpaper) -> std::optional<fs::path> {
        ++reads[wallpaper];
        return wallpaper ? media : data;
    };
    UserStorage first;
    Expect(first.Initialize(profile.program, profile.local, true, lookup), "inherit original picker choices");
    const auto settings = first.Directory(false), library = first.Directory(true);
    Expect(settings.parent_path() == data && library.parent_path() == media &&
           fs::is_directory(settings) && fs::is_directory(library) && reads[0] == 1 && reads[1] == 1,
           "original choices are the storage roots themselves, not parents for Data and Wallpapers");
    Put(settings / "dock.json", "new settings");
    Put(library / "media" / "old.jpg", "new wallpaper");

    const auto reinstalled = area / "reinstalled", next = area / "new-choice";
    fs::create_directory(reinstalled);
    fs::create_directory(next);
    UserStorage restart;
    Expect(restart.Initialize(reinstalled, profile.local, true, lookup) &&
           restart.Directory(false) == settings && restart.Directory(true) == library &&
           reads[0] == 1 && reads[1] == 1, "reinstallation honors both inherited roots without looking them up again");
    Expect(restart.SetDirectory(true, next) && !restart.Pending(true).empty() && restart.Pending(false).empty(),
           "a new wallpaper choice can supersede the original one independently");
    const auto chosen = restart.Pending(true);
    UserStorage moved;
    Expect(moved.Initialize(reinstalled, profile.local, true, lookup) && moved.Directory(false) == settings &&
           moved.Directory(true) == chosen && chosen.parent_path() == next / "Wallpapers" &&
           Read(chosen / "media" / "old.jpg") == "new wallpaper" && Read(settings / "dock.json") == "new settings",
           "a newer selection moves only the new private wallpaper store");
    UserStorage stable;
    Expect(stable.Initialize(profile.program, profile.local, true, lookup) &&
           stable.Directory(false) == settings && stable.Directory(true) == chosen && reads[0] == 1 && reads[1] == 1 &&
           Read(data / "dock.json") == "original settings" && Read(media / "media" / "old.jpg") == "original wallpaper",
           "neither a changed installation nor the old choices can override newer settings or modify original files");
}

void OriginalEmptyLocations(const fs::path& area) {
    const Profile profile(area);
    const auto data = area / "Data", media = area / "Wallpapers";
    fs::create_directory(data);
    fs::create_directory(media);
    UserStorage storage;
    Expect(storage.Initialize(profile.program, profile.local, true, [&](bool wallpaper) -> std::optional<fs::path> {
               return wallpaper ? media : data;
           }) && storage.Directory(false).parent_path() == data && storage.Directory(true).parent_path() == media &&
           fs::is_directory(storage.Directory(false)) && fs::is_directory(storage.Directory(true)) &&
           !fs::exists(data / "Data") && !fs::exists(media / "Wallpapers"),
           "empty but accessible original Data and Wallpapers folders are inherited without repeating their names");
}

void SharedOriginalLocation(const fs::path& area) {
    const Profile profile(area);
    const auto shared = area / L"共用存放位置";
    Put(shared / "same.txt", "old");
    const auto lookup = [&](bool) -> std::optional<fs::path> { return shared; };
    UserStorage first;
    Expect(first.Initialize(profile.program, profile.local, true, lookup), "open a common original folder");
    const auto data = first.Directory(false), media = first.Directory(true);
    Expect(data.parent_path() == shared && media.parent_path() == shared &&
           fs::is_directory(data) && fs::is_directory(media) && !fs::equivalent(data, media),
           "co-located original stores get separate private children");
    Put(data / "same.txt", "data");
    Put(media / "same.txt", "wallpaper");
    UserStorage restart;
    profile.Start(restart);
    Expect(restart.Directory(false) == data && restart.Directory(true) == media &&
           Read(data / "same.txt") == "data" && Read(media / "same.txt") == "wallpaper" &&
           Read(shared / "same.txt") == "old", "the three namespaces stay separate after restart without a lookup");
}

void OfflineOriginalLocation(const fs::path& area, bool offlineWallpaper) {
    const Profile profile(area);
    const auto original = area / L"外接盘" / L"自选位置";
    const auto record = profile.local / (offlineWallpaper ? "wallpaper-location-v1.json" : "data-location-v1.json");
    bool known = false;
    const auto lookup = [&](bool wallpaper) -> std::optional<fs::path> {
        if (wallpaper != offlineWallpaper) return fs::path{};
        if (!known) return std::nullopt;
        return original;
    };
    UserStorage unknown;
    Expect(unknown.Initialize(profile.program, profile.local, true, lookup) && unknown.MoveFailed(offlineWallpaper) &&
           !fs::exists(record), "an unreadable old profile is not an automatic location choice");
    known = true;
    UserStorage missing;
    Expect(missing.Initialize(profile.program, profile.local, true, lookup) && missing.MoveFailed(offlineWallpaper) &&
           !fs::exists(original) && !fs::exists(record),
           "never recreate an offline original folder or persist a replacement for it");
    Put(missing.Directory(offlineWallpaper) / "saved-offline.txt", "last edit");
    Put(original / "existing.txt", "reconnected");
    UserStorage online;
    Expect(online.Initialize(profile.program, profile.local, true, lookup) &&
           !online.MoveFailed(offlineWallpaper) && online.Directory(offlineWallpaper).parent_path() == original &&
           Read(online.Directory(offlineWallpaper) / "saved-offline.txt") == "last edit" &&
           online.Directory(!offlineWallpaper).parent_path() == profile.program / (offlineWallpaper ? "Data" : "Wallpapers") &&
           fs::is_regular_file(record) && Read(original / "existing.txt") == "reconnected",
           "a reconnected original location is inherited while the other store remains automatic");
}

void IndependentChoices(const fs::path& area) {
    const Profile profile(area);
    const auto dataParent = area / L"我的数据", mediaParent = area / L"我的图片";
    const auto relocated = area / "second-install", third = area / "third-install";
    for (const auto& folder : {dataParent, mediaParent, relocated, third}) fs::create_directory(folder);
    UserStorage initial;
    profile.Start(initial);
    const auto data = initial.Directory(false), media = initial.Directory(true);
    const auto chosenData = dataParent / "Data" / data.filename();
    const auto chosenMedia = mediaParent / "Wallpapers" / media.filename();
    Put(data / "Widgets" / "tasks.txt", "before");
    Put(media / "media" / "import.jpg", "image");
    Put(dataParent / "other.txt", "unrelated");
    Expect(!initial.SetDirectory(false, media) && !initial.SetDirectory(true, data) &&
           !initial.SetDirectory(false, data) && !initial.SetDirectory(true, media) &&
           initial.Pending(false).empty() && initial.Pending(true).empty(),
           "never put a store under either active private directory");
    Expect(initial.SetDirectory(false, dataParent) && initial.SetDirectory(true, mediaParent) &&
           initial.Pending(false) == chosenData && initial.Pending(true) == chosenMedia &&
           initial.Directory(false) == data && initial.Directory(true) == media,
           "both changes are scheduled independently without switching running writers");
    Expect(initial.SetDirectory(true, profile.program) && initial.Pending(true).empty() &&
           initial.Pending(false) == chosenData, "reselecting one current parent cancels only that change");
    Put(data / "Widgets" / "tasks.txt", "saved before exit");

    UserStorage afterData;
    profile.Start(afterData);
    Expect(afterData.Directory(false) == chosenData && afterData.Directory(true) == media &&
           afterData.Pending(false).empty() && afterData.Pending(true).empty() &&
           !afterData.MoveFailed(false) && !afterData.MoveFailed(true) &&
           !fs::exists(data) && Read(chosenData / "Widgets" / "tasks.txt") == "saved before exit" &&
           Read(media / "media" / "import.jpg") == "image", "only data moves after the first restart");
    Expect(afterData.SetDirectory(true, mediaParent) && afterData.SetDirectory(false, profile.program) &&
           afterData.SetDirectory(false, dataParent) && afterData.Pending(false).empty() &&
           afterData.Pending(true) == chosenMedia, "cancel a reset by choosing the active custom parent");
    Put(media / "media" / "import.jpg", "saved before second exit");

    UserStorage afterMedia;
    profile.Start(afterMedia);
    Expect(afterMedia.Directory(false) == chosenData && afterMedia.Directory(true) == chosenMedia &&
           afterMedia.Pending(true).empty() && !fs::exists(media) &&
           Read(chosenMedia / "media" / "import.jpg") == "saved before second exit",
           "only wallpaper media move on the second restart");
    UserStorage reinstalled;
    Expect(reinstalled.Initialize(relocated, profile.local) && reinstalled.Directory(false) == chosenData &&
           reinstalled.Directory(true) == chosenMedia, "custom stores stay in place when the installation moves");
    Expect(reinstalled.SetDirectory(false, relocated) &&
           reinstalled.Pending(false) == relocated / "Data" / data.filename() &&
           reinstalled.Pending(true).empty(), "selecting the installation restores automatic routing for data only");

    UserStorage automatic;
    Expect(automatic.Initialize(relocated, profile.local) &&
           automatic.Directory(false) == relocated / "Data" / data.filename() &&
           automatic.Directory(true) == chosenMedia && !fs::exists(chosenData) &&
           Read(dataParent / "other.txt") == "unrelated", "reset retires the private source, never its parent");
    UserStorage next;
    Expect(next.Initialize(third, profile.local) && next.Directory(false) == third / "Data" / data.filename() &&
           next.Directory(true) == chosenMedia &&
           Read(next.Directory(false) / "Widgets" / "tasks.txt") == "saved before exit" &&
           Read(next.Directory(true) / "media" / "import.jpg") == "saved before second exit",
           "after reinstall, only the reset store follows the program");
}

void RetrySelection(const fs::path& area) {
    const Profile profile(area);
    const auto parent = area / "selection";
    fs::create_directory(parent);
    UserStorage initial;
    profile.Start(initial);
    const auto original = initial.Directory(true);
    const auto target = parent / "Wallpapers" / original.filename();
    Put(original / "media" / "image.jpg", "first version");
    Expect(initial.SetDirectory(true, parent) && initial.Pending(true) == target &&
           initial.SetDirectory(false, parent), "two distinct stores may share one parent");
    // The destination changed after the picker accepted it, before the application restarted.
    Put(target / "media" / "image.jpg", "not ours");
    UserStorage blocked;
    profile.Start(blocked);
    Expect(blocked.MoveFailed(true) && !blocked.MoveFailed(false) && blocked.Directory(true) == original &&
           blocked.Directory(false) == parent / "Data" / original.filename() &&
           Read(original / "media" / "image.jpg") == "first version" &&
           Read(target / "media" / "image.jpg") == "not ours",
           "a late wallpaper conflict keeps the old writer active without blocking the data move");
    Put(original / "media" / "image.jpg", "written after conflict");
    const auto saved = area / "occupied-copy";
    fs::rename(target, saved);
    UserStorage retried;
    profile.Start(retried);
    Expect(!retried.MoveFailed(true) && retried.Pending(true).empty() && retried.Directory(true) == target &&
           Read(target / "media" / "image.jpg") == "written after conflict" && !fs::exists(original) &&
           Read(saved / "media" / "image.jpg") == "not ours",
           "retry the latest source after the obstruction is removed");
}

void OldLocationRecords(const fs::path& area) {
    const Profile profile(area);
    UserStorage previous;
    profile.Start(previous);
    // Before manual routing, version 1 recorded only the active directory.
    for (const bool wallpaper : {false, true}) {
        const auto folder = previous.Directory(wallpaper);
        Put(folder / "kept.txt", wallpaper ? "wallpaper" : "settings");
        const auto file = profile.local / (wallpaper ? "wallpaper-location-v1.json" : "data-location-v1.json");
        Put(file, nlohmann::json{{"version", 1}, {"active", folder.u8string()}}.dump());
    }
    const auto changed = area / "new-install";
    fs::create_directory(changed);
    UserStorage upgraded;
    Expect(upgraded.Initialize(changed, profile.local), "read both location files without the new fields");
    for (const bool wallpaper : {false, true}) {
        const auto expected = changed / (wallpaper ? "Wallpapers" : "Data") / previous.Directory(wallpaper).filename();
        Expect(upgraded.Directory(wallpaper) == expected && upgraded.Pending(wallpaper).empty() &&
               !upgraded.MoveFailed(wallpaper) && Read(expected / "kept.txt") == (wallpaper ? "wallpaper" : "settings"),
               "legacy automatic locations follow the executable without losing content");
    }
}
void RemovedAutomaticFolder(const fs::path& area) {
    const Profile profile(area);
    UserStorage initial;
    profile.Start(initial);
    const auto settings = initial.Directory(false), library = initial.Directory(true);
    Put(settings / "old.txt", "wiped with the installation");
    Put(library / "old-jpg.txt", "wiped with the installation");
    Put(profile.local / "Settings" / "theme.txt", "preview theme");
    Put(profile.local / "Settings" / "Wallpapers" / "kept.txt", "preview wallpaper");
    // Removing the installation folder before reinstalling in place leaves the
    // automatic location records pointing at deleted private folders.
    Expect(fs::remove_all(profile.program / "Data") > 0 && fs::remove_all(profile.program / "Wallpapers") > 0 &&
           fs::create_directories(profile.program / "Data") && fs::create_directories(profile.program / "Wallpapers") &&
           fs::exists(profile.local / "data-location-v1.json") &&
           fs::exists(profile.local / "wallpaper-location-v1.json") &&
           !fs::exists(settings) && !fs::exists(library),
           "simulate an install folder removed while the location records survive");
    UserStorage restored;
    Expect(restored.Initialize(profile.program, profile.local) && restored.Directory(false) == settings &&
           restored.Directory(true) == library && !restored.MoveFailed(false) && !restored.MoveFailed(true) &&
           Read(settings / "theme.txt") == "preview theme" && Read(library / "kept.txt") == "preview wallpaper",
           "stale automatic records are recreated from the preview instead of blocking startup");
    Put(restored.Directory(false) / "after.txt", "works");
    UserStorage next;
    Expect(next.Initialize(profile.program, profile.local) && next.Directory(false) == settings &&
           next.Directory(true) == library && Read(settings / "after.txt") == "works",
           "the recreated automatic stores are recorded and reused");
}

} // namespace

int main() {
    try {
        // The build tree may be reached through a junction; use its real path.
        const auto build = fs::canonical(fs::current_path());
        const auto root = build / (L"user-storage-" + std::to_wstring(GetCurrentProcessId()) +
                                  L"-" + std::to_wstring(GetTickCount64()));
        Expect(fs::create_directory(root), "create a unique storage fixture");
        PreviewAndMoves(root / "moves");
        OccupiedDestination(root / "conflict");
        BlockedInstallation(root / "fallback");
        FollowInstallation(root / "relocate");
        OriginalCustomLocations(root / "original");
        OriginalEmptyLocations(root / "empty");
        SharedOriginalLocation(root / "shared");
        OfflineOriginalLocation(root / "offline-data", false);
        OfflineOriginalLocation(root / "offline-media", true);
        IndependentChoices(root / "manual");
        RetrySelection(root / "retry");
        OldLocationRecords(root / "old-routes");
        RemovedAutomaticFolder(root / "removed-folder");
        Expect(fs::canonical(root).parent_path() == build, "fixture remains in this build tree");
        fs::remove_all(root);
        std::cout << "PASS: original and preview locations, shared and offline roots, custom choices, retry and fallback\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
