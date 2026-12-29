#include "apps/settings-shell/upgrade_profile.h"
#include "platform/windows/account/credentials.h"
#include "core/application_settings/application_settings.h"
#include "core/desktop_icons/desktop_icons_store.h"
#include "core/dock/dock_model.h"
#include "core/menu_bar/menu_bar.h"
#include "core/taskbar/taskbar_store.h"
#include "core/widget/widget_preferences.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using namespace lume;
using remake::PrepareUpgradeProfile;
using remake::UpgradeProfilePaths;
void Check(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}
void Put(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file) throw std::runtime_error("fixture write");
}
std::string Get(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
struct Fixture {
    fs::path root;
    UpgradeProfilePaths paths;
    explicit Fixture(fs::path directory) : root(std::move(directory)),
        paths{root / L"old-settings", root / L"new-settings", root / L"new-account", root / L"old-account"} {}
};
std::string Dock(bool enabled = true) {
    dock::Preferences value;
    value.enabled = enabled;
    value.pinned = {"C:\\Windows\\System32\\notepad.exe"};
    std::string bytes;
    Check(dock::Encode(value, bytes), "fixture dock encode");
    return bytes;
}
std::string Island() {
    constexpr widget::Limits limits{260, 48, 220, 44, 560, 220};
    auto value = widget::Defaults(limits);
    value.enabled = true;
    value.x = -420;
    value.y = 35;
    std::string bytes;
    Check(widget::Encode(value, bytes, limits), "fixture island encode");
    return bytes;
}
std::string Icons() {
    desktop_icons::Preferences value;
    value.enabled = true;
    std::string bytes;
    Check(desktop_icons::Encode(value, bytes), "fixture icons encode");
    return bytes;
}
std::string Taskbar() {
    taskbar::Record value;
    value.preferences.enabled = true;
    std::string bytes;
    Check(taskbar::Encode(value, bytes), "fixture taskbar encode");
    return bytes;
}
void BasicSource(const Fixture& fixture) {
    auto settings = application_settings::Preferences{};
    settings.language = "en";
    settings.autostart = false;
    settings.updateReminders = false;
    settings.wallpaperDirectory = "D:\\OldWallpapers";
    settings.performanceSettings.fullscreenBehavior = "ignore";
    settings.interfaceScale = 50;
    Put(fixture.paths.legacySettingsRoot / L"application-settings.json",
        application_settings::EncodePreferences(settings));
    Put(fixture.paths.legacySettingsRoot / L"dock-preferences.json", Dock());
    Put(fixture.paths.legacySettingsRoot / L"dock-preferences.json.bak", Dock(false));
    Put(fixture.paths.legacySettingsRoot / L"desktop-icons-preferences.json", Icons());
    Put(fixture.paths.legacySettingsRoot / L"taskbar-state.json", Taskbar());
    Put(fixture.paths.legacySettingsRoot / L"dynamic-island-preferences.json", Island());
    Put(fixture.paths.legacySettingsRoot / L"dynamic-island-preferences-display.json",
        R"({"version":1,"topOffsetDip":22,"compactPlayback":false})");
    Put(fixture.paths.legacySettingsRoot / L"dynamic-island-preferences-notifications.json", "invalid retired settings");
    Put(fixture.paths.legacySettingsRoot / L"dynamic-island-preferences.json.tools-settings", "invalid retired settings");
    Put(fixture.paths.legacySettingsRoot / L"glass-settings.json", R"({"version":1,"profile":{"blurRadius":42}})");
}
void ImportAndPreserve(const fs::path& root) {
    const Fixture fixture(root / L"import");
    BasicSource(fixture);
    Put(fixture.paths.legacyAccountRoot / L"account.credentials", "opaque-old-credentials");
    const auto result = PrepareUpgradeProfile(fixture.paths);
    Check(result.ok && result.importedFiles == 4, "only system choices, Dock icons and Explorer recovery cross shells");
    for (const auto* file : {L"dock.json", L"dock.json.bak"}) {
        dock::Preferences dockPrefs;
        Check(dock::Decode(Get(fixture.paths.settingsRoot / file), dockPrefs,
            [](std::string_view value){ return std::string(value); }) && dockPrefs.enabled && dockPrefs.animation &&
            dockPrefs.pinned == std::vector<std::string>{"C:\\Windows\\System32\\notepad.exe"},
            "both live and fallback Dock use new appearance and retain pinned items");
    }
    for (const auto* file : {L"dynamic-island.json", L"dynamic-island-display.json", L"dynamic-island.json.tools-settings",
             L"dynamic-island-notifications.json", L"materials.json", L"desktop-icons.json"})
        Check(!fs::exists(fixture.paths.settingsRoot / file), "do not import retired appearance, layout or switches");
    const auto settings = application_settings::DecodePreferences(Get(fixture.paths.settingsRoot / L"application-settings.json"));
    Check(settings.error.empty() && settings.preferences.language == "en" && !settings.preferences.autostart &&
        !settings.preferences.updateReminders && settings.preferences.wallpaperDirectory.empty() &&
        settings.preferences.interfaceScale == application_settings::Preferences{}.interfaceScale &&
        settings.preferences.performanceSettings == application_settings::Preferences{}.performanceSettings,
        "system choices survive while application scale and playback settings start fresh");
    Check(result.selectedAccountRoot == fixture.paths.legacyAccountRoot, "old account stays at its DPAPI root");
    Check(!fs::exists(fixture.paths.remakeAccountRoot), "credentials are never copied to a new directory");
    Check(Get(fixture.paths.legacyAccountRoot / L"account.credentials") == "opaque-old-credentials",
        "account bytes are not changed");
    Check(Get(fixture.paths.legacySettingsRoot / L"dock-preferences.json") == Dock(), "old settings remain intact");
    Check(Get(fixture.paths.settingsRoot / L"upgrade-profile-v1" / L"dock" / L"dock.json") == Dock(),
        "the imported generation keeps an original backup");
    Put(fixture.paths.settingsRoot / L"dock.json", Dock(false));
    const auto again = PrepareUpgradeProfile(fixture.paths);
    Check(again.ok && !again.importedFiles && Get(fixture.paths.settingsRoot / L"dock.json") == Dock(false),
        "relaunch does not replace settings saved by the new client");
    fs::remove(fixture.paths.legacyAccountRoot / L"account.credentials");
    Put(fixture.paths.remakeAccountRoot / L"account.credentials", "different-credentials");
    Check(PrepareUpgradeProfile(fixture.paths).selectedAccountRoot == fixture.paths.legacyAccountRoot,
        "a persisted account choice preserves logout and never selects another account");
}
void ExistingGroupsWin(const fs::path& root) {
    const Fixture fixture(root / L"existing");
    BasicSource(fixture);
    Put(fixture.paths.settingsRoot / L"dock.json.bak", "existing-damaged-backup");
    Put(fixture.paths.settingsRoot / L"dynamic-island-display.json", "existing-sidecar");
    Put(fixture.paths.settingsRoot / L"desktop-icons.json.corrupt.123", "quarantine");
    Put(fixture.paths.settingsRoot / L"application-settings.json", "existing-invalid-settings");
    Put(fixture.paths.remakeAccountRoot / L"account.device", "existing-device");
    Put(fixture.paths.legacyAccountRoot / L"account.credentials", "old-credentials");
    const auto result = PrepareUpgradeProfile(fixture.paths);
    Check(result.ok && result.importedFiles == 1, "each existing group wins independently");
    Check(!fs::exists(fixture.paths.settingsRoot / L"dock.json") &&
        !fs::exists(fixture.paths.settingsRoot / L"dynamic-island.json") &&
        !fs::exists(fixture.paths.settingsRoot / L"desktop-icons.json"), "backup and sidecars block the entire group");
    Check(Get(fixture.paths.settingsRoot / L"application-settings.json") == "existing-invalid-settings",
        "a damaged new profile is never replaced with old defaults");
    Check(Get(fixture.paths.settingsRoot / L"dock.json.bak") == "existing-damaged-backup",
        "existing backup is retained byte for byte");
    Check(result.selectedAccountRoot == fixture.paths.remakeAccountRoot, "existing new account state takes priority");
}
void FailureAndRetry(const fs::path& root) {
    const Fixture fixture(root / L"retry");
    BasicSource(fixture);
    const auto app = fixture.paths.legacySettingsRoot / L"application-settings.json";
    const auto original = Get(app);
    Put(app, "invalid");
    auto first = PrepareUpgradeProfile(fixture.paths);
    Check(!first.ok && !first.settingsError.empty() && first.accountError.empty() &&
        !first.CanRestore(L"application-settings.json") && !fs::exists(fixture.paths.settingsRoot / app.filename()),
        "an unreadable application group must not create live defaults");
    Check(remake::ApplyDesktopDefaults120(fixture.paths.settingsRoot, first) && first.CanRestore(L"dock.json"),
        "independent groups still migrate and receive their defaults");
    Put(fixture.paths.settingsRoot / L"dock.json", Dock(false));
    Put(app, original);
    auto retry = PrepareUpgradeProfile(fixture.paths);
    Check(retry.ok && retry.importedFiles == 1 && remake::ApplyDesktopDefaults120(fixture.paths.settingsRoot, retry) &&
        Get(fixture.paths.settingsRoot / L"dock.json") == Dock(false), "retry preserves later changes to the Dock");

    const Fixture offline(root / L"offline");
    auto missing = offline.paths;
    missing.legacySettingsUnavailable = missing.legacyAccountUnavailable = true;
    auto blocked = PrepareUpgradeProfile(missing);
    Check(!blocked.ok && !remake::ApplyDesktopDefaults120(missing.settingsRoot, blocked) &&
        !blocked.CanRestore(L"dock.json") && !fs::exists(missing.settingsRoot / "dock.json") &&
        !fs::exists(missing.settingsRoot / "account-storage.json"), "missing drive does not claim an empty profile");
    BasicSource(offline);
    Put(offline.paths.legacyAccountRoot / "account.device", "old-device");
    missing.legacySettingsUnavailable = false;
    auto partial = PrepareUpgradeProfile(missing);
    Check(!partial.ok && partial.settingsError.empty() && !partial.accountError.empty() &&
        !fs::exists(missing.settingsRoot / "account-storage.json") && fs::exists(missing.settingsRoot / "dock.json"),
        "missing credentials do not prevent independent content imports or claim a new account");
    auto online = PrepareUpgradeProfile(offline.paths);
    Check(online.ok && remake::ApplyDesktopDefaults120(offline.paths.settingsRoot, online) &&
        online.selectedAccountRoot == offline.paths.legacyAccountRoot &&
        Get(offline.paths.settingsRoot / "dock.json").find("notepad.exe") != std::string::npos,
        "reconnected drive restores icons and the original device");

    const Fixture recovery(root / L"backup");
    Put(recovery.paths.legacySettingsRoot / L"dock-preferences.json", "invalid");
    Put(recovery.paths.legacySettingsRoot / L"dock-preferences.json.bak", Dock());
    const auto recovered = PrepareUpgradeProfile(recovery.paths);
    Check(recovered.ok && Get(recovery.paths.settingsRoot / L"dock.json").find("notepad.exe") != std::string::npos,
        "a valid old backup recovers a damaged primary");
    Check(Get(recovery.paths.legacySettingsRoot / L"dock-preferences.json") == "invalid",
        "recovering a backup leaves the damaged original in place");
}
void InterruptedCommit(const fs::path& root) {
    const Fixture fixture(root / L"interrupted");
    BasicSource(fixture);
    Check(PrepareUpgradeProfile(fixture.paths).ok, "journal fixture imported");
    const auto archive = fixture.paths.settingsRoot / L"upgrade-profile-v1" / L"dock";
    const auto live = fixture.paths.settingsRoot / L"dock.json";
    const auto backup = fixture.paths.settingsRoot / L"dock.json.bak";
    const auto expected = Get(live);
    fs::remove(archive / L"complete");
    fs::remove(backup);
    fs::remove(fixture.paths.legacySettingsRoot / L"dock-preferences.json.bak");
    const auto replay = PrepareUpgradeProfile(fixture.paths);
    Check(replay.ok && replay.importedFiles == 2 && fs::exists(backup),
        "an interrupted group resumes from its archive even when the old source changes");
    fs::remove(archive / L"complete");
    Put(backup, "newer-user-value");
    const auto conflict = PrepareUpgradeProfile(fixture.paths);
    Check(!conflict.ok && Get(backup) == "newer-user-value" && Get(live) == expected,
        "a recovery conflict never deletes previously present files");
}
void DpapiContinuation(const fs::path& root) {
    const Fixture fixture(root / L"dpapi");
    BasicSource(fixture);
    namespace native = lume::platform::windows::account;
    const lume::account::Credentials synthetic{
        "fictional-local-refresh-token", "isolated-profile-user", "fictional-test-nonce"};
    native::DpapiCredentials original(fixture.paths.legacyAccountRoot.u8string());
    original.Save(synthetic);
    const auto device = original.DeviceId();
    const auto encrypted = Get(fixture.paths.legacyAccountRoot / L"account.credentials");
    const auto prepared = PrepareUpgradeProfile(fixture.paths);
    Check(prepared.ok && prepared.selectedAccountRoot == fixture.paths.legacyAccountRoot,
        "DPAPI account remains at its existing storage path");
    native::DpapiCredentials continued(prepared.selectedAccountRoot.u8string());
    const auto restored = continued.Load();
    Check(restored && restored->refreshToken == synthetic.refreshToken &&
        restored->subject == synthetic.subject && restored->nonce == synthetic.nonce &&
        continued.DeviceId() == device,
        "the production DPAPI adapter restores synthetic credentials after profile selection");
    Check(Get(fixture.paths.legacyAccountRoot / L"account.credentials") == encrypted &&
        !fs::exists(fixture.paths.remakeAccountRoot / L"account.credentials"),
        "profile upgrade neither rewrites nor copies encrypted credentials");
    continued.Clear();
    const auto restart = PrepareUpgradeProfile(fixture.paths);
    native::DpapiCredentials afterLogout(restart.selectedAccountRoot.u8string());
    Check(restart.ok && restart.selectedAccountRoot == prepared.selectedAccountRoot && !afterLogout.Load(),
        "logout followed by a fresh production adapter never reimports an old identity");
}
void MarkerErrors(const fs::path& root) {
    const Fixture fixture(root / L"marker");
    BasicSource(fixture);
    Put(fixture.paths.settingsRoot / L"account-storage.json", R"({"version":1,"root":"relative"})");
    const auto result = PrepareUpgradeProfile(fixture.paths);
    Check(!result.ok && !result.accountError.empty() && result.settingsError.empty() &&
        result.selectedAccountRoot.empty(), "an invalid marker reports an account error without switching identities");
    Check(fs::exists(fixture.paths.settingsRoot / L"dock.json"), "an account error does not discard imported settings");
    Check(Get(fixture.paths.settingsRoot / L"account-storage.json") == R"({"version":1,"root":"relative"})",
        "an invalid marker is preserved for repair");

    const Fixture fresh(root / L"fresh");
    const auto selected = PrepareUpgradeProfile(fresh.paths);
    Check(selected.ok && selected.selectedAccountRoot == fresh.paths.remakeAccountRoot &&
        !fs::exists(fresh.paths.remakeAccountRoot), "a fresh install records the new account root without credentials");
    auto invalid = fresh.paths;
    invalid.settingsRoot = L"relative";
    Check(!PrepareUpgradeProfile(invalid).ok, "relative profile roots are rejected");
}

void DesktopDefaults(const fs::path& root) {
    const auto key = [](std::string_view path) { return std::string(path); };
    const auto verify = [&](const fs::path& path, bool hasContent) {
        dock::Preferences bar;
        Check(dock::Decode(Get(path / "dock.json"), bar, key) && bar.enabled && bar.animation &&
            !bar.frosted && !bar.transparent && !bar.acrylic &&
            bar.iconScale == 100 && bar.iconSpacing == 10 && !bar.reflection && bar.edge == dock::Edge::Bottom &&
            bar.screen == -1 && bar.screenIdentity.empty() && bar.launchpadEnabled && !bar.launchpadMaximized &&
            bar.launchpadScale == 100 && bar.launchpadIconScale == 100, "Dock and launchpad defaults");
        Check(hasContent ? bar.pinned.size() == 1 && !bar.lumeVisible && bar.lumePosition == 1 && bar.added.size() == 1 &&
            bar.removed.size() == 1 && bar.order.at(0) == "collection:books" &&
            bar.collections.at(0).paths == bar.added && bar.dockCollections.at(0) == "books" :
            bar.pinned.empty() && bar.collections.empty() && bar.added.empty(), "only the user's library is retained");
        menu_bar::Preferences menu;
        Check(menu_bar::Decode(Get(path / "menu-bar.json"), menu) && menu.enabled && menu.allDisplays &&
            menu.applicationMenus && menu.reserveWorkArea && menu.hideFullscreen &&
            menu.material == menu_bar::Material::Frosted, "menu defaults");
        taskbar::Record task;
        Check(taskbar::Decode(Get(path / "taskbar.json"), task) && task.preferences.enabled &&
            task.preferences.transparentTaskbar && task.preferences.autoHideTaskbar &&
            task.preferences.hideBehavior == taskbar::HideBehavior::FullyHidden, "taskbar defaults");
        Check(hasContent ? task.originalAutoHide && task.ownsAutoHide && task.appearances.at(0).window == 81 &&
            task.hiddenTaskbars.at(0).window == 93 : !taskbar::HasRecovery(task), "retain local Explorer recovery only");
        desktop_icons::Preferences icons;
        Check(desktop_icons::Decode(Get(path / "desktop-icons.json"), icons) && icons.enabled &&
            icons.enableAutoHide && icons.autoHideDelay == 5 && icons.showIconsOnAnyInput && !icons.fullyHidden &&
            !icons.manuallyHidden, "desktop icon settings use the fresh defaults");
        widget::Preferences island;
        Check(widget::Decode(Get(path / "dynamic-island.json"), island, {260, 48, 220, 44, 560, 220}) &&
            island.enabled && island.width == 260 && island.height == 48 && !island.placed, "island defaults");
    };
    const Fixture fresh(root / L"desktop-fresh");
    auto profile = PrepareUpgradeProfile(fresh.paths);
    Check(profile.ok && remake::ApplyDesktopDefaults120(fresh.paths.settingsRoot, profile),
        "fresh defaults");
    verify(fresh.paths.settingsRoot, false);
    Check(!fs::exists(fresh.paths.settingsRoot / "Widgets"), "do not block separate legacy widget import");

    const Fixture fixture(root / L"desktop-upgrade");
    BasicSource(fixture);
    const auto& path = fixture.paths.settingsRoot;
    const auto& old = fixture.paths.legacySettingsRoot;
    dock::Preferences bar;
    bar.iconScale = 75;
    bar.frosted = true;
    bar.lumeVisible = false;
    bar.launchpadScale = 140;
    bar.launchpadIconScale = 60;
    bar.screen = 2;
    bar.screenIdentity = "old display";
    bar.launchpadMaximized = true;
    bar.pinned = {"C:\\Tools\\app.exe"};
    bar.lumePosition = 1;
    bar.added = {"C:\\Books\\notes.txt"};
    bar.removed = {"C:\\Tools\\removed.exe"};
    bar.collections = {{"books", "Books", bar.added}};
    bar.dockCollections = {"books"};
    bar.order = {"collection:books"};
    std::string bytes;
    Check(dock::Encode(bar, bytes), "personal dock fixture");
    Put(old / "dock-preferences.json", bytes);
    taskbar::Record task;
    task.ownsAutoHide = task.originalAutoHide = true;
    task.appearances.push_back({81, 82, 83});
    taskbar::Visibility hidden;
    hidden.window = 93;
    hidden.process = 94;
    hidden.processCreated = 95;
    task.hiddenTaskbars.push_back(hidden);
    Check(taskbar::Encode(task, bytes), "recovery fixture");
    Put(old / "taskbar-state.json", bytes);
    desktop_icons::Preferences icons;
    icons.manuallyHidden = true;
    Check(desktop_icons::Encode(icons, bytes), "manual hide fixture");
    Put(old / "desktop-icons-preferences.json", bytes);
    Put(old / "dynamic-island-preferences-display.json",
        R"({"version":1,"countdownDate":123,"countdownTitle":"Trip","countdownReminder":true,"lastCountdownNoticeDay":122,"screen":1,"screenIdentity":"previous","scalePercent":120,"expandedSize":"small","shape":"capsule","expandedLayout":7})");
    Put(path / "menu-bar.json", menu_bar::Encode({false, false, false, false, false, menu_bar::Material::Transparent}));
    Put(path / "materials.json", R"({"version":1,"profile":{"blurEdge":1},"corners":{"dock":8,"organizer":15}})");
    Put(path / "Wallpapers" / "selection.json", "wallpaper");
    Put(fixture.paths.legacyAccountRoot / "account.credentials", "account");
    profile = PrepareUpgradeProfile(fixture.paths);
    Check(profile.ok && remake::ApplyDesktopDefaults120(path, profile), "reset after import");
    verify(path, true);
    Check(Get(path / "upgrade-profile-v1/dock/dock.json") == Get(old / "dock-preferences.json"),
        "archive contains original Dock, not converted data");
    Check(!fs::exists(path / "dynamic-island.json.tools-settings") && !fs::exists(path / "dynamic-island-display.json") &&
        Get(path / "Wallpapers" / "selection.json") == "wallpaper" &&
        Get(fixture.paths.legacyAccountRoot / "account.credentials") == "account", "only user data survives");
    const auto glass = nlohmann::json::parse(Get(path / "materials.json"));
    Check(!glass.contains("corners") && glass.at("profile").empty(), "full native material defaults and natural radii");
    Put(path / "dock.json", Dock(false));
    Put(path / "dynamic-island-display.json", R"({"version":1,"scalePercent":125})");
    profile = PrepareUpgradeProfile(fixture.paths);
    Check(profile.ok && remake::ApplyDesktopDefaults120(path, profile) &&
        Get(path / "dock.json") == Dock(false) &&
        Get(path / "dynamic-island-display.json") == R"({"version":1,"scalePercent":125})",
        "restart keeps changes made after the upgrade");
}

void DesktopDefaultsRetry(const fs::path& root) {
    const auto path = root / "desktop-retry";
    Put(path / "dock.json", "corrupt");
    Put(path / "dock.json.bak", Dock(false));
    Put(path / "desktop-icons.json.bak", Icons());
    Put(path / "dynamic-island.json", R"({"version":99})");
    Put(path / "dynamic-island.json.bak", Island());
    Put(path / "taskbar.json", "damaged");
    remake::UpgradeProfileResult profile;
    Check(!remake::ApplyDesktopDefaults120(path, profile) && !profile.CanRestore(L"dynamic-island.json") &&
        !profile.CanRestore(L"taskbar.json") && profile.CanRestore(L"dock.json"), "incomplete profile is retryable");
    Check(Get(path / "desktop-defaults-120-v1-shell" / "dock.json") == "corrupt" &&
        Get(path / "dock.json.bak") == Dock(false) && Get(path / "dock.json").find("notepad.exe") != std::string::npos &&
        fs::exists(path / "desktop-icons.json"), "recover main from valid backup without losing the originals");
    Check(Get(path / "dynamic-island.json") == R"({"version":99})" && Get(path / "taskbar.json") == "damaged",
        "do not overwrite a newer schema or an unrecoverable file");
    Put(path / "dock.json", Dock(false));
    Put(path / "dynamic-island.json", Island());
    Put(path / "taskbar.json", Taskbar());
    profile = {};
    Check(remake::ApplyDesktopDefaults120(path, profile) && Get(path / "dock.json") == Dock(false) &&
        Get(path / "taskbar.json") != Taskbar(), "retry only unfinished files");
}
}
int main(int argc, char** argv) {
    try {
        Check(argc == 2, "supply an isolated fixture root");
        // Production rejects reparse points. Resolve only the test output root,
        // because the developer workspace and build directory may be junctions.
        fs::create_directories(fs::u8path(argv[1]));
        const auto root = fs::canonical(fs::u8path(argv[1])) /
            (L"profile-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        fs::create_directories(root);
        ImportAndPreserve(root);
        ExistingGroupsWin(root);
        FailureAndRetry(root);
        InterruptedCommit(root);
        MarkerErrors(root);
        DpapiContinuation(root);
        DesktopDefaults(root);
        DesktopDefaultsRetry(root);
        std::cout << "PASS: profile import, fresh and upgraded desktop, preservation, recovery, retry, logout\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
