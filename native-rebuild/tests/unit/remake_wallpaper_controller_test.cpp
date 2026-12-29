#include "apps/settings-shell/wallpaper/wallpaper_controller.h"
#include "apps/settings-shell/wallpaper/wallpaper_topics.h"
#include "core/wallpaper/library.h"
#include "platform/windows/wallpaper/download.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace lume::wallpaper;
using lume::remake::WallpaperController;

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

// No network or desktop operations run in this fixture.
CatalogItem Item(std::string id, bool image) {
    return {id, id, image ? MediaKind::Image : MediaKind::Video,
        "https://static.lumedesktop.com/lume/" + id + ".jpg",
        "https://static.lumedesktop.com/lume/" + id + (image ? ".jpg" : ".mp4"),
        1920, 1080, 100, std::string(64, 'a')};
}

void NoPreviousLibrary(const fs::path& area) {
    const auto program = area / "program";
    const auto local = area / "appdata" / "Lume";
    const auto current = area / "appdata" / "LumeRemake" / "Settings" / "Wallpapers";
    fs::create_directories(program);
    fs::create_directories(current);
    std::ofstream(current / "library.json") << R"({"version":1,"items":[]})";
    // A stale automatic Data registration resolves to the per-user path.
    // Neither the old profile nor either of the old libraries need exist.
    const lume::remake::LegacyWallpaperPaths paths{local,program,local};
    std::atomic<unsigned> requests{0};
    WallpaperController controller([&](bool,const CatalogCursor&,const std::atomic<bool>&) {
        ++requests;
        return CatalogResult{{}, "unexpected-network"};
    });
    Expect(controller.Initialize(GetModuleHandleW(nullptr),nullptr,current.u8string(),{}, {}, paths),
        "open the new library without a previous profile");
    const auto& state = controller.State();
    Expect(!controller.Open(false,true) && !controller.OpenPanel(0), "reject remote gallery routes");
    Expect(controller.Open(), "open default local collection");
    Wait([&]{return state.itemsVersion && !controller.HasWork();},"load local library");
    Expect(state.error.empty() && state.items.empty(), "no spurious old storage banner");
    Expect(!controller.EnsureCatalog(true) && !controller.EnsureCatalog(false) &&
        !controller.EnsureFeatured() && !controller.Refresh(true) && !controller.LoadMore(false) &&
        !controller.Download("direct"), "remote commands must not be submitted");
    controller.Close();
    Wait([&]{return !controller.HasWork();}, "release unused projection");
    controller.ReleaseIdle();
    Expect(!requests && !fs::exists(program/"Data") && !fs::exists(program/"Wallpapers") && !fs::exists(local),
        "no catalog calls or old profile writes");
    controller.Shutdown();
}

void RetainedFrames(const fs::path& area) {
    const auto root=area/"program"/"Wallpapers";
    lume::remake::LegacyWallpaperPaths paths;
    paths.frameRoot=area/L"用户"/"Wallpapers"/"frames";
    fs::create_directories(root/"frames");
    std::ofstream(root/"preferences.json")<<R"({"version":1,"pauseFullscreen":false,"displays":[]})";
    std::ofstream(root/"frames"/"frames.json")<<R"({"9":{"key":"unrelated"}})";
    WallpaperController controller([](bool,const CatalogCursor&,const std::atomic<bool>&) {
        return CatalogResult{{},"offline"};
    });
    const auto start=[&] {
        return controller.Initialize(GetModuleHandleW(nullptr),nullptr,root.u8string(),{},{},paths);
    };
    Expect(start()&&!fs::exists(root/"media")&&!fs::exists(paths.frameRoot),
        "unrelated frame metadata beside relocated media must not start desktop restoration");
    fs::create_directories(paths.frameRoot);
    std::ofstream(paths.frameRoot/"frames.json")<<R"({"1":{"key":"saved|cover"}})";
    Expect(start()&&fs::is_directory(root/"media"),
        "pending restoration in the retained folder starts the isolated session with the new media root");
    controller.Shutdown();
}

void LegacyWallpaperChoice(const fs::path& area) {
    using Paths = lume::remake::LegacyWallpaperPaths;
    const Paths paths{area / "Data", area / "program", area / "Lume"};
    const auto current = area / "current", custom = area / L"我的壁纸";
    const auto config = paths.settings / "application-settings.json";
    const auto backup = paths.settings / "application-settings.json.bak";
    const auto preferred = [&] { return Paths::Preferred(paths.settings); };
    Expect(preferred() == fs::path{} && !fs::exists(paths.settings),
        "no previous profile means automatic storage without creating a profile");
    // A fresh/portable install has no legacy settings root. It must read as
    // "no previous library", not as an unreadable old location (nullopt), which
    // would surface WALLPAPER_LEGACY_STORAGE_UNAVAILABLE on every launch.
    auto fresh = paths;
    fresh.settings.clear();
    Expect(fresh.Find(current) == std::string{}, "an absent legacy profile is an empty library, not an error");
    fresh.settingsUnavailable = true;
    Expect(!fresh.Find(current), "only an unreadable legacy profile blocks discovery");
    fs::create_directories(paths.settings);
    fs::create_directory(custom);
    lume::application_settings::Preferences settings;
    settings.wallpaperDirectory = custom.u8string();
    std::ofstream(config) << lume::application_settings::EncodePreferences(settings);
    Expect(preferred() == custom && paths.Find(current) == std::string{} && fs::is_empty(custom),
        "retain an explicit empty download directory even before the first manifest");

    const auto installed = paths.program / "Wallpapers";
    fs::create_directories(installed);
    std::ofstream(installed / "library.json") << R"({"version":1,"items":[]})";
    fs::rename(custom, area / "offline");
    Expect(preferred() == custom && !paths.Find(current) && !fs::exists(custom),
        "retain the offline choice without falling back to a different library");
    fs::rename(area / "offline", custom);
    std::ofstream(custom / "library.json") << R"({"version":1,"items":[]})";
    fs::rename(config, backup);
    Expect(preferred() == custom && paths.Find(current) == custom.u8string() && !fs::exists(config),
        "read a valid settings backup without restoring files in the original profile");
    std::ofstream(config) << "{";
    Expect(preferred() == custom && paths.Find(current) == custom.u8string() && fs::file_size(config) == 1,
        "a truncated primary allows a valid backup to supply the selected folder");
    settings.wallpaperDirectory.clear();
    std::ofstream(config) << lume::application_settings::EncodePreferences(settings);
    Expect(preferred() == fs::path{} && paths.Find(current) == installed.u8string(),
        "an explicit reset to the default wins over an older custom path in the backup");
    auto moved = paths;
    moved.previousProgram = area / "original-install";
    const auto previous = moved.previousProgram / "Wallpapers";
    fs::create_directories(previous);
    std::ofstream(previous / "library.json") << R"({"version":1,"items":[]})";
    Expect(moved.Find(current) == previous.u8string(), "the old installation library survives a manual relocation");
    settings.wallpaperDirectory = custom.u8string();
    std::ofstream(config) << lume::application_settings::EncodePreferences(settings);
    Expect(moved.Find(current) == custom.u8string(), "a custom library still overrides the previous installation");
    fs::remove(config);
    fs::create_directory(config);
    Expect(!preferred() && !paths.Find(current),
        "an unreadable primary must not redirect storage to the backup or the installation");
}

void ProtectDownload(const fs::path& root, CatalogItem item, const std::string& body) {
    Library library(root.u8string());
    Expect(library.Load().ok,"load fixture library");
    fs::create_directories(root/"media");
    const auto file=root/"media"/(item.id+".apk");
    std::string error;
    auto writer=lume::platform::windows::wallpaper::MakeProtectedWriterFactory(root.u8string())(
        file.u8string(),error);
    Expect(writer&&writer->Append(reinterpret_cast<const std::uint8_t*>(body.data()),body.size(),error)&&
        writer->Finish(error),"protect offline fixture");
    writer.reset();
    item.sizeBytes=body.size();
    Expect(library.RegisterDownload(item,file.u8string()).ok,"register protected download");
}

void DownloadedOriginals(const fs::path& area) {
    namespace net = lume::platform::windows::wallpaper;
    const lume::remake::LegacyWallpaperPaths paths{area/"Data",area/"program",area/"Lume"};
    const auto current = area/"current", previous = paths.program/"Wallpapers";
    const auto bitmap = [](char gray) {
        constexpr DWORD pixels=128*256*3;
        const BITMAPFILEHEADER file{0x4d42,pixels+54,0,0,54};
        const BITMAPINFOHEADER info{sizeof(BITMAPINFOHEADER),128,256,1,24,BI_RGB,pixels,0,0,0,0};
        std::string bytes(reinterpret_cast<const char*>(&file),sizeof file);
        bytes.append(reinterpret_cast<const char*>(&info),sizeof info);
        return bytes.append(pixels,gray);
    };
    // Keep the fixture ID and metadata hash identical to exercise cache isolation
    // when a missing new file makes the gallery fall back to the previous store.
    const auto image = Item("overlap",true);
    ProtectDownload(current,image,bitmap(45));
    ProtectDownload(previous,image,bitmap(110));
    ProtectDownload(current,Item("missing",true),bitmap(55));
    fs::remove(current/"media"/"missing.apk");
    const auto project = [&] {
        WallpaperController controller([](bool,const CatalogCursor&,const std::atomic<bool>&) {
            return CatalogResult{{Item("overlap",true),Item("remote",true)}, {}, true,false};
        });
        Expect(controller.Initialize(GetModuleHandleW(nullptr),nullptr,current.u8string(),{},{},paths) &&
               controller.Open(true),"open local contents of both libraries");
        const auto& state=controller.State();
        Wait([&]{return state.itemsVersion&&!controller.HasWork();},"project the downloaded originals");
        const auto find = [&](const std::string& id) -> const lume::remake::WallpaperItem& {
            const auto row=std::find_if(state.items.begin(),state.items.end(),[&](const auto& item){return item.id==id;});
            Expect(row!=state.items.end(),"missing projected wallpaper");
            return *row;
        };
        const auto& selected=find("overlap");
        Expect(!selected.inCatalog && selected.downloaded && selected.openOriginal && !selected.originalKey.empty() &&
               selected.originalKey.find_first_of(":/\\")==std::string::npos && selected.thumbnail==image.thumbnailUrl,
               "the local preview uses a non-path cache key and leaves the gallery cover unchanged");
        Expect(find("missing").missing && !find("missing").openOriginal && find("missing").originalKey.empty(),
               "missing files have no local reader");
        return selected;
    };
    const auto read = [](const auto& card, const std::string& expected) {
        // The page can hand a job to a worker and close before it opens the file.
        std::async(std::launch::async,[open=card.openOriginal,&expected] {
            auto source=open();
            std::string bytes(expected.size(),'\0'),error;
            std::size_t count=0;
            Expect(source.bytes==expected.size() && source.read &&
                   source.read(0,bytes.data(),bytes.size(),count) && count==expected.size() && bytes==expected,
                   "read original bytes from the selected store after its session closes");
            net::StaticImage decoded;
            Expect(net::LoadStaticImage(L"",&source,128,256,false,nullptr,decoded,error)==net::StaticImageLoad::Loaded &&
                   decoded.sourceWidth==128 && decoded.sourceHeight==256 && decoded.pixels.size()==128*256,
                   "decode original dimensions from a seekable protected source");
        }).get();
    };
    const auto primary=project();
    read(primary,bitmap(45));
    fs::rename(current/"media"/"overlap.apk",current/"media"/"overlap.offline");
    Expect(!std::async(std::launch::async,primary.openOriginal).get().read,
           "a retained factory does not keep the file open or return stale pixels");
    const auto fallback=project();
    Expect(primary.originalKey!=fallback.originalKey,"switching library invalidates the original preview");
    read(fallback,bitmap(110));
}

void LegacyMedia(const fs::path& area) {
    const auto current = area / "current";
    const auto custom = area / L"自选目录";
    const lume::remake::LegacyWallpaperPaths paths{area / "Data",area / "program",area / "Lume"};
    const auto installed = paths.program / "Wallpapers", historical = paths.localData / "Wallpapers";
    const auto snapshot = [](const fs::path& file) {
        std::ifstream stream(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>());
    };
    const auto protect = [](const fs::path& root, const std::string& id, const std::string& body) {
        auto item=Item(id,false);
        item.title=body;
        ProtectDownload(root,item,body);
    };
    Expect(paths.Find(current)==std::string{}&&!fs::exists(paths.program)&&!fs::exists(paths.localData),
        "fresh install discovery leaves all folders alone");
    protect(historical,"historical","legacy");
    fs::rename(historical/"library.json",historical/"library.json.bak");
    Expect(paths.Find(current)==historical.u8string()&&!fs::exists(current),
        "discover historical backup without moving it or creating the first-run target");
    Expect(paths.Find(historical)==std::string{},"never attach the active library twice");
    protect(current,"overlap","new");
    protect(installed,"installed","old");
    Expect(paths.Find(current)==installed.u8string(),"program library takes priority over historical fallback");
    fs::create_directories(paths.settings);
    lume::application_settings::Preferences preferences;
    preferences.wallpaperDirectory=custom.u8string();
    const auto config=paths.settings/"application-settings.json";
    std::ofstream(config)<<lume::application_settings::EncodePreferences(preferences);
    protect(custom,"overlap","previous");
    protect(custom,"saved","video");
    const auto photo=area/"local.bmp";
    std::ofstream(photo)<<"BM";
    Library prior(custom.u8string());
    Expect(prior.Load().ok,"open previous library");
    const auto imported=prior.ImportLocal(photo.u8string());
    Expect(imported.ok&&paths.Find(current)==custom.u8string(),"custom wallpaper directory wins");
    std::ofstream(custom/"preferences.json") <<
        R"({"version":1,"pauseFullscreen":true,"displays":[{"display":"1","wallpaperId":"saved","paused":false,"volume":75,"fit":"contain"}]})";
    std::ofstream(custom/"favorites.json")<<R"({"version":1,"ids":[")"<<imported.id<<R"("]})";
    const auto manifest=snapshot(custom/"library.json"), original=snapshot(current/"library.json");
    const auto oldKey=snapshot(custom/"cache-key.bin"), oldPlayback=snapshot(custom/"preferences.json");
    const auto retiredFavorites=snapshot(custom/"favorites.json");
    WallpaperController controller([](bool,const CatalogCursor&,const std::atomic<bool>&) {
        return CatalogResult{{Item("saved",false)}, {}, false,true};
    });
    const auto& state=controller.State();
    const auto open=[&] {
        Expect(controller.Initialize(GetModuleHandleW(nullptr),nullptr,current.u8string(),
            {}, {}, paths),
            "initialize with a previous media source");
        Expect(!controller.HasWork(),"old playback preferences never start a player");
        Expect(controller.Open(true),"open offline collection");
        Wait([&]{return state.itemsVersion&&!controller.HasWork();},"load both library projections");
    };
    open();
    Expect(std::all_of(state.items.begin(),state.items.end(),[](const auto& item){
        return !item.openOriginal && item.originalKey.empty();
    }),"protected videos and imported photos keep their original preview routes");
    Expect(state.items.size()==3&&state.items.front().title==L"new"&&
        std::all_of(state.items.begin(),state.items.end(),[](const auto& item){
            return item.inLibrary&&item.downloaded&&!item.favorite;
        })&&state.items.back().id==imported.id&&fs::u8path(state.items.back().thumbnail)==fs::u8path(imported.path)&&
        std::none_of(state.displays.begin(),state.displays.end(),[](const auto& d){return !d.wallpaperId.empty();}),
        "new copy wins duplicate IDs; old media appear without old settings or favorites");
    std::atomic<int> preview{0};
    Expect(controller.PreviewVideo("saved",[&](std::wstring,auto openStream){
        std::atomic<bool> cancel{false};
        auto* stream=openStream?openStream(cancel):nullptr;
        char data[5]{};
        ULONG count=0;
        const bool ok=stream&&SUCCEEDED(stream->Read(data,5,&count))&&count==5&&std::string(data,5)=="video";
        if(stream)stream->Release();
        preview=ok?1:-1;
    }),"request encrypted legacy preview");
    Wait([&]{return preview.load()!=0;},"preview completed");
    Expect(preview==1,"preview uses the previous library's DPAPI key");
    Expect(controller.ToggleFavorite(imported.id)&&state.items.back().favorite,
        "a user may like an imported legacy photo in the new library");
    Expect(controller.ToggleFavorite("saved"), "favorite a downloaded video without an account");
    controller.Shutdown();
    open();
    Expect(std::any_of(state.items.begin(),state.items.end(),[](const auto& row){
        return row.id=="saved" && row.favorite;
    }), "downloaded video favorite survives restart");
    Expect(controller.ToggleFavorite("saved"), "unfavorite downloaded video locally");
    Expect(controller.Remove("saved"),"remove previous item from new collection");
    Wait([&]{return state.items.size()==2&&!controller.HasWork();},"hide previous item");
    controller.Shutdown();
    open();
    Expect(state.items.size()==2&&state.items.back().favorite&&controller.ToggleFavorite(imported.id)&&!state.items.back().favorite,
        "cancel a new local favorite after restart");
    Expect(!controller.Download("saved"), "hidden content must not trigger an online download");
    controller.Shutdown();
    open();
    Expect(state.items.size()==2&&!state.items.back().favorite&&snapshot(custom/"favorites.json")==retiredFavorites,
        "a retired local favorites file cannot revive a cancelled favorite");
    controller.Shutdown();
    Expect(snapshot(custom/"library.json")==manifest&&snapshot(current/"library.json")==original&&
        snapshot(custom/"cache-key.bin")==oldKey&&snapshot(custom/"preferences.json")==oldPlayback&&
        !fs::exists(current/"preferences.json")&&fs::exists(custom/"media"/"saved.apk"),
        "no legacy writes, automatic desktop changes, duplicate charges or primary manifest replacement");
}
} // namespace

int main() {
    const auto area = fs::current_path() / "wallpaper-controller-fixture" /
        (std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    try {
        Expect(fs::create_directories(area), "create unique fixture directory");
        NoPreviousLibrary(area/"no-previous");
        RetainedFrames(area/"retained-frames");
        LegacyWallpaperChoice(area/"legacy-choice");
        DownloadedOriginals(area/"originals");
        LegacyMedia(area/"legacy");
        fs::remove_all(area);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
