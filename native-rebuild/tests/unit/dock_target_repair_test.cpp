#include "platform/windows/dock/dock_target_repair.h"
#include "platform/windows/organizer/organizer_text.h"
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace lume::platform::windows;

void Check(bool result, const char* label) {
    if (!result) throw std::runtime_error(label);
}

void ShortcutScenario(const fs::path& root, const fs::path& executable) {
    using Microsoft::WRL::ComPtr;
    using Cache = dock_sources::DockShortcutCache;
    const auto linkFile = root / L"任意名称.lnk";
    const auto pin = OrganizerUtf8(linkFile.native());
    const auto writeLink = [&](const fs::path& target, const wchar_t* args = L"") {
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
              SUCCEEDED(link->SetPath(target.c_str())) && SUCCEEDED(link->SetArguments(args)) &&
              SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(linkFile.c_str(), TRUE)), "save isolated shortcut");
    };
    std::vector<Cache::RegisteredApp> apps{{L"Lume.ExampleApp", executable.native()}};
    unsigned calls = 0;
    Cache cache([&] { ++calls; return apps; });
    cache.Refresh({pin});
    Check(cache.LaunchPath(pin).empty() && calls == 0, "a missing link is never guessed from its name");
    writeLink(executable);
    cache.Refresh({pin});
    Check(cache.LaunchPath(pin) == pin && calls == 0, "a live link always retains its shell semantics");
    Check(fs::remove(linkFile), "remove the test link only");
    cache.Refresh({pin});
    Check(cache.LaunchPath(pin) == "shell:AppsFolder\\Lume.ExampleApp" && calls == 1,
          "an exact registered file identity survives a refresh and link deletion");
    apps.push_back({L"Another.Profile", executable.native()});
    Check(cache.LaunchPath(pin).empty(), "two AppsFolder items with one target are ambiguous");
    apps = {{L"Lume.ExampleApp", (root / executable.filename()).native()}};
    Check(cache.LaunchPath(pin).empty(), "filename alone is never enough");
    apps = {{L"Lume.ExampleApp", executable.native()}};
    cache.Refresh({});
    cache.Refresh({pin});
    Check(cache.LaunchPath(pin).empty(), "unpin forgets the identity, even if the same path is added again");
    writeLink(executable, L"--profile-directory=Work");
    cache.Refresh({pin});
    Check(fs::remove(linkFile) && cache.LaunchPath(pin).empty(), "never lose link arguments");
    const auto browser = root / L"chrome.exe";
    fs::copy_file(executable, browser);
    writeLink(browser);
    cache.Refresh({pin});
    apps = {{L"Chrome", browser.native()}};
    Check(fs::remove(linkFile) && cache.LaunchPath(pin).empty(), "no cross-profile recovery by shared host");
    const auto explorer = root / L"explorer.exe";
    fs::copy_file(executable, explorer);
    writeLink(explorer, L"shell:AppsFolder\\Lume.TestPackage_123!App");
    cache.Refresh({pin});
    apps = {{L"Lume.TestPackage_123!OtherApp", {}}};
    Check(fs::remove(linkFile) && cache.LaunchPath(pin).empty(), "never substitute another app in a package");
    apps = {{L"Lume.TestPackage_123!App", {}}};
    Check(cache.LaunchPath(pin) == "shell:AppsFolder\\Lume.TestPackage_123!App",
          "recover the full original application ID with the registered casing");
    apps.clear();
    Check(cache.LaunchPath(pin).empty(), "a removed registration is not cached");
}

void Scenario(const fs::path& root, const fs::path& executable) {
    auto make = [&](const fs::path& relative) {
        const auto file = root / relative;
        fs::create_directories(file.parent_path());
        // A real PE file is required; no test or installed executable is launched.
        fs::copy_file(executable, file);
        return file;
    };
    const auto expect = [&](const fs::path& pinned, const fs::path& expected, const char* label) {
        Check(dock_sources::RepairDockTarget(OrganizerUtf8(pinned.native())) == OrganizerUtf8(expected.native()), label);
    };
    const auto original = root / L"编辑器\\app-1.8.0\\bin\\Edit.exe";
    make(L"编辑器\\app-1.7.9\\bin\\Edit.exe");
    make(L"编辑器\\app-9.0.0-beta\\bin\\Edit.exe");
    make(L"编辑器\\app-9.0.0\\Edit.exe");
    make(L"编辑器\\app-9.0.0\\bin\\Viewer.exe");
    make(L"别的应用\\app-9.0.0\\bin\\Edit.exe");
    expect(original, original, "no downgrade, no other product, channel, filename or relative path");
    make(L"编辑器\\app-1.9.0\\bin\\Edit.exe");
    const auto newest = make(L"编辑器\\app-1.10.0\\bin\\Edit.exe");
    expect(original, newest, "numeric newest version under the original product root");
    const auto live = root / L"编辑器\\app-1.9.0\\bin\\Edit.exe";
    expect(live, live, "an existing pin wins even when a newer version is installed");
    make(L"编辑器\\app-1.010.0\\bin\\Edit.exe");
    expect(original, original, "ambiguous equal version candidates cannot redirect clicks");
    const auto package = root / L"WindowsApps\\LumeTestFake_2.0.0.0_x64__abcdefghijklm\\Studio.EXE";
    make(L"WindowsApps\\LumeTestFake_9.1.0.0_x64__abcdefghijklm\\Studio.EXE");
    expect(package, package, "an unregistered WindowsApps directory is not an installed package");
    const auto nested = root / L"lume1.2.0\\Family\\v2.0.0.0\\Studio.EXE";
    const auto updated = make(L"lume1.2.0\\Family\\v2.1.0.0\\Studio.EXE");
    make(L"lume9.9.9\\Family\\v2.0.0.0\\Studio.EXE");
    expect(nested, updated, "the nearest version changes without redirecting through an ancestor");
    const auto invalid = root / L"Music\\1.0\\Player.exe";
    fs::create_directories(root / L"Music\\2.0");
    std::ofstream(root / L"Music\\2.0\\Player.exe") << "incomplete update";
    expect(invalid, invalid, "non-executable content is not a valid upgrade");
    for (const auto* leaf : {L"Update.exe", L"Setup.exe", L"chrome.exe", L"Chat.lnk", L"Chat.url", L"Chat.txt"}) {
        make(fs::path(L"Chat\\app-2.0") / leaf);
        const auto path = root / L"Chat\\app-1.0" / leaf;
        expect(path, path, "updaters, installers, shortcuts and non-app targets remain untouched");
    }
    make(L"Desktop\\app-2.0\\Test.exe");
    const auto shared = root / L"Desktop\\app-1.0\\Test.exe";
    expect(shared, shared, "a shared folder is not a product identity");
    for (const std::string path : {"", "shell:AppsFolder\\Package!App", "relative\\app-1.0\\Test.exe",
                                   "\\\\host\\share\\app-1.0\\Test.exe"})
        Check(dock_sources::RepairDockTarget(path) == path, "non-local path preserved");
}
}

int main() {
    try {
        Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM apartment for test links");
        struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
        wchar_t buffer[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, buffer, ARRAYSIZE(buffer));
        Check(length && length < ARRAYSIZE(buffer), "find the test binary");
        // Build worktrees and their artifact directory can themselves be
        // junctions. Exercise ordinary local installs on their physical paths.
        const auto executable = fs::canonical(fs::path(buffer));
        const auto root = executable.parent_path() /
            (L"dock-repair-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        Check(fs::create_directory(root), "create isolated fixture beside the test binary");
        struct Cleanup {
            fs::path path;
            ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
        } cleanup{root};
        Scenario(root, executable);
        ShortcutScenario(root, executable);
        std::cout << "DOCK_TARGET_REPAIR_PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "DOCK_TARGET_REPAIR_FAIL " << error.what() << '\n';
        return 1;
    }
}
