#include "apps/settings-shell/upgrade_profile.h"
#include "apps/settings-shell/desktop_icons/desktop_icons_defaults.h"
#include "apps/settings-shell/dock/dock_controller.h"
#include "apps/settings-shell/island/island_controller.h"
#include "apps/settings-shell/taskbar/taskbar_defaults.h"
#include "apps/shell/dynamic_island_session.h"
#include "core/application_settings/application_settings.h"
#include "core/desktop_icons/desktop_icons_store.h"
#include "core/dock/dock_model.h"
#include "core/menu_bar/menu_bar.h"
#include "core/taskbar/taskbar_store.h"
#include "core/wallpaper/default_profile.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "core/widget/widget_preferences.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace lume::remake {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr std::size_t FileLimit = 512 * 1024;
constexpr wchar_t AccountMarker[] = L"account-storage.json";
constexpr wchar_t ArchiveFolder[] = L"upgrade-profile-v1";
constexpr wchar_t DesktopArchive[] = L"desktop-defaults-120-v1-shell";
// Only system choices, Dock contents and Explorer recovery state cross
// shells. Widget data and the wallpaper library have separate importers.
enum class Kind { Application, Dock, Taskbar };
struct Group { const wchar_t* id; const wchar_t* from; const wchar_t* to; Kind kind; };
constexpr Group Groups[] = {
    {L"application", L"application-settings.json", L"application-settings.json", Kind::Application},
    {L"dock", L"dock-preferences.json", L"dock.json", Kind::Dock},
    {L"taskbar", L"taskbar-state.json", L"taskbar.json", Kind::Taskbar},
};

struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
fs::path Absolute(const fs::path& path) {
    if (path.empty() || !path.is_absolute() || path.wstring().find(L'\0') != std::wstring::npos ||
        path.wstring().size() > 32000) throw std::runtime_error("path");
    const auto result = path.lexically_normal();
    if (result == result.root_path()) throw std::runtime_error("path");
    return result;
}
bool Exists(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) return true;
    const auto error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
    throw std::runtime_error("read");
}
void Directory(const fs::path& path, bool create) {
    const auto normalized = Absolute(path);
    fs::path part;
    for (const auto& component : normalized) {
        part /= component;
        if (part == normalized.root_name()) continue;
        const auto attributes = GetFileAttributesW(part.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) continue;
            throw std::runtime_error("directory");
        }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("directory");
    }
    if (create) {
        std::error_code error;
        fs::create_directories(normalized, error);
        if (error) throw std::runtime_error("directory");
        Directory(normalized, false);
    }
}
std::string Read(const fs::path& path, std::size_t maximum = FileLimit) {
    Directory(path.parent_path(), false);
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER length{};
    if (file.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(file.value, &length) || length.QuadPart < 0 ||
        static_cast<std::uint64_t>(length.QuadPart) > maximum) throw std::runtime_error("read");
    std::string bytes(static_cast<std::size_t>(length.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) ||
        read != bytes.size()) throw std::runtime_error("read");
    return bytes;
}
void WriteNew(const fs::path& path, std::string_view bytes) {
    Directory(path.parent_path(), true);
    Handle file{CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) throw std::runtime_error("write");
    DWORD written = 0;
    if (!WriteFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
        written != bytes.size() || !FlushFileBuffers(file.value)) {
        CloseHandle(file.value);
        file.value = INVALID_HANDLE_VALUE;
        DeleteFileW(path.c_str());
        throw std::runtime_error("write");
    }
}
Json Object(const std::string& bytes, std::size_t maximum = FileLimit) {
    if (bytes.empty() || bytes.size() > maximum) throw std::runtime_error("schema");
    std::vector<std::set<std::string>> keys;
    const auto parsed = Json::parse(bytes, [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 24) throw std::runtime_error("schema");
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        if (event == Json::parse_event_t::key &&
            (keys.empty() || !keys.back().insert(value.get<std::string>()).second))
            throw std::runtime_error("schema");
        if (event == Json::parse_event_t::object_end) keys.pop_back();
        return true;
    });
    if (!parsed.is_object()) throw std::runtime_error("schema");
    return parsed;
}
std::string PathKey(std::string_view value) {
    if (value.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (!length) return {};
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), wide.data(), length);
    std::replace(wide.begin(), wide.end(), L'/', L'\\');
    CharLowerBuffW(wide.data(), static_cast<DWORD>(wide.size()));
    const int count = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, result.data(), count, nullptr, nullptr);
    return result;
}
bool ResetDock(const std::string* old, std::string& bytes);
bool ResetTaskbar(const std::string* old, std::string& bytes);
std::string ImportValue(Kind kind, const std::string& original) {
    (void)Object(original);
    std::string bytes;
    if (kind == Kind::Application) {
        const auto decoded = application_settings::DecodePreferences(original);
        if (decoded.error.empty()) {
            application_settings::Preferences next;
            next.language = decoded.preferences.language;
            next.autostart = decoded.preferences.autostart;
            next.updateReminders = decoded.preferences.updateReminders;
            return application_settings::EncodePreferences(next);
        }
    } else if (kind == Kind::Dock ? ResetDock(&original, bytes) : ResetTaskbar(&original, bytes)) {
        return bytes;
    }
    throw std::runtime_error("source-invalid");
}
struct SavedFile {
    std::wstring name;
    std::string bytes;
};
bool ExistingGroup(const Group& group, const fs::path& target) {
    for (const auto* suffix : {L"", L".bak", L".corrupt"})
        if (Exists(target / (std::wstring(group.to) + suffix))) return true;
    const auto prefix = std::wstring(group.to) + L".corrupt.";
    for (const auto& entry : fs::directory_iterator(target))
        if (entry.path().filename().wstring().compare(0, prefix.size(), prefix) == 0) return true;
    return false;
}
std::vector<SavedFile> ReadSource(const Group& group, const fs::path& legacy) {
    const auto primary = legacy / group.from;
    const auto backup = fs::path(primary.wstring() + L".bak");
    const bool hasPrimary = Exists(primary), hasBackup = Exists(backup);
    if (!hasPrimary && !hasBackup) return {};
    const auto valid = [&](const std::string& bytes) {
        try { return !ImportValue(group.kind, bytes).empty(); } catch (...) { return false; }
    };
    const auto previous = hasBackup ? Read(backup) : std::string{};
    auto bytes = hasPrimary ? Read(primary) : std::string{};
    const bool backupOk = hasBackup && valid(previous);
    if (!valid(bytes)) {
        if (!backupOk) throw std::runtime_error("source-invalid");
        bytes = previous;
    }
    std::vector<SavedFile> result{{group.to, std::move(bytes)}};
    if (backupOk) result.push_back({std::wstring(group.to) + L".bak", previous});
    return result;
}
void StoreArchive(const fs::path& archive, const std::vector<SavedFile>& files) {
    const auto pending = fs::path(archive.wstring() + L".pending");
    // All names are fixed mappings. A partial staging directory may only contain
    // files from this import. Refuse unexpected content instead of removing it.
    if (Exists(pending)) {
        Directory(pending, false);
        std::set<std::wstring> allowed{L"manifest.json"};
        for (const auto& file : files) allowed.insert(file.name);
        for (const auto& entry : fs::directory_iterator(pending))
            if (!allowed.count(entry.path().filename().wstring())) throw std::runtime_error("archive-conflict");
        for (const auto& name : allowed) {
            const auto old = pending / name;
            if (Exists(old)) {
                (void)Read(old);
                if (!DeleteFileW(old.c_str())) throw std::runtime_error("archive-write");
            }
        }
        if (!fs::remove(pending)) throw std::runtime_error("archive-write");
    }
    Directory(pending, true);
    Json manifest{{"version", 1}, {"files", Json::array()}};
    for (const auto& file : files) {
        WriteNew(pending / file.name, file.bytes);
        manifest["files"].push_back(fs::path(file.name).u8string());
    }
    WriteNew(pending / L"manifest.json", manifest.dump());
    if (!MoveFileExW(pending.c_str(), archive.c_str(), MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("archive-write");
}
std::vector<SavedFile> ReadArchive(const fs::path& archive, const Group& group) {
    const auto manifest = Object(Read(archive / L"manifest.json", 8192), 8192);
    const std::wstring main = group.to;
    if (manifest.size() != 2 || !manifest.contains("version") || manifest["version"] != 1 ||
        !manifest.contains("files") || !manifest["files"].is_array() || manifest["files"].empty() ||
        manifest["files"].size() > 2) throw std::runtime_error("archive-invalid");
    std::set<std::wstring> seen;
    std::vector<SavedFile> files;
    for (const auto& value : manifest["files"]) {
        if (!value.is_string()) throw std::runtime_error("archive-invalid");
        const auto name = fs::u8path(value.get<std::string>()).wstring();
        if ((name != main && name != main + L".bak") || !seen.insert(name).second)
            throw std::runtime_error("archive-invalid");
        // Keep the archive byte-for-byte, but never expose an old visual
        // profile through either the live file or its recovery backup.
        files.push_back({name, ImportValue(group.kind, Read(archive / name))});
    }
    if (!seen.count(main)) throw std::runtime_error("archive-invalid");
    return files;
}
std::size_t CommitArchive(const fs::path& target, const fs::path& archive, const Group& group) {
    const auto files = ReadArchive(archive, group);
    std::vector<fs::path> owned;
    try {
        // Check every file before publishing any additional member of the group.
        for (const auto& file : files) {
            const auto path = target / file.name;
            if (Exists(path)) {
                if (Read(path) != file.bytes) throw std::runtime_error("target-conflict");
            }
        }
        for (const auto& file : files) {
            const auto path = target / file.name;
            if (Exists(path)) {
                if (Read(path) != file.bytes) throw std::runtime_error("target-conflict");
                continue;
            }
            WriteNew(path, file.bytes);
            owned.push_back(path);
        }
        WriteNew(archive / L"complete", "1");
        return files.size();
    } catch (...) {
        // Never remove a file changed by another writer after it was published.
        for (const auto& path : owned) {
            const auto match = std::find_if(files.begin(), files.end(),
                [&](const SavedFile& file) { return path.filename() == file.name; });
            try {
                if (match != files.end() && Read(path) == match->bytes) DeleteFileW(path.c_str());
            } catch (...) {}
        }
        throw;
    }
}
void ImportSettings(const UpgradeProfilePaths& paths, UpgradeProfileResult& result) {
    const auto target = Absolute(paths.settingsRoot);
    Directory(target, true);
    if (paths.legacySettingsRoot.empty() && !paths.legacySettingsUnavailable) return;
    const auto legacy = paths.legacySettingsUnavailable ? fs::path{} : Absolute(paths.legacySettingsRoot);
    const auto archiveRoot = target / ArchiveFolder;
    Directory(archiveRoot, true);
    for (const auto& group : Groups) {
        try {
            const auto archive = archiveRoot / group.id;
            Directory(archive, false);
            if (Exists(archive / L"complete")) {
                if (Read(archive / L"complete", 8) != "1") throw std::runtime_error("archive-invalid");
                continue;
            }
            if (!Exists(archive)) {
                if (ExistingGroup(group, target)) continue;
                if (paths.legacySettingsUnavailable) throw std::runtime_error("source-unavailable");
                Directory(legacy, false);
                if (!Exists(legacy)) continue;
                const auto files = ReadSource(group, legacy);
                if (files.empty()) continue;
                StoreArchive(archive, files);
            }
            result.importedFiles += CommitArchive(target, archive, group);
        } catch (const std::exception& error) {
            result.deferredSettings.insert(group.to);
            if (!result.settingsError.empty()) result.settingsError += ",";
            result.settingsError += fs::path(group.id).u8string() + "/" + error.what();
        }
    }
}

// Only the visual defaults are shared across installations. Build the Dock
// from those defaults and carry forward this user's library and its order.
bool ResetDock(const std::string* old, std::string& bytes) {
    auto next = DockController::Defaults();
    if (old) {
        dock::Preferences saved;
        if (!dock::Decode(*old, saved, PathKey, true)) return false;
        next.pinned = std::move(saved.pinned);
        next.added = std::move(saved.added);
        next.removed = std::move(saved.removed);
        next.order = std::move(saved.order);
        next.collections = std::move(saved.collections);
        next.dockCollections = std::move(saved.dockCollections);
        next.lumePosition = saved.lumePosition;
        next.lumeVisible = saved.lumeVisible;
    }
    return dock::Valid(next, PathKey) && dock::Encode(next, bytes);
}
bool ResetTaskbar(const std::string* old, std::string& bytes) {
    taskbar::Record record;
    if (old && !taskbar::Decode(*old, record)) return false;
    // The rest of this record journals the real Explorer state for recovery.
    record.preferences = DefaultTaskbarPreferences();
    return taskbar::Encode(record, bytes);
}
bool ResetIcons(const std::string* old, std::string& bytes) {
    desktop_icons::Preferences saved;
    if (old && !desktop_icons::Decode(*old, saved)) return false;
    return desktop_icons::Encode(DefaultDesktopIconsPreferences(), bytes);
}
bool ResetMenu(const std::string* old, std::string& bytes) {
    menu_bar::Preferences saved;
    if (old && !menu_bar::Decode(*old, saved)) return false;
    bytes = menu_bar::Encode({});
    return true;
}
bool ResetIsland(const std::string* old, std::string& bytes) {
    constexpr auto limits = shell::DynamicIslandSession::Limits;
    widget::Preferences saved;
    if (old && !widget::Decode(*old, saved, limits)) return false;
    auto next = widget::Defaults(limits);
    next.enabled = IslandController::DefaultEnabled;
    return widget::Encode(next, bytes, limits);
}
bool ResetIslandDisplay(const std::string* old, std::string& bytes) {
    if (!old) return true;
    auto value = Object(*old, 8192);
    if (value.value("version", 0) != 1) return false;
    bytes = Json{{"version", 1}}.dump();
    return true;
}
bool ResetMaterials(const std::string* old, std::string& bytes) {
    if (!old) return true;
    const auto value = Object(*old, 16384);
    if (value.value("version", 0) != 1 || !value.contains("profile") || !value["profile"].is_object()) return false;
    // An empty profile is decoded using the native shell's MaterialDefaults.
    bytes = Json{{"version", 1}, {"profile", Json::object()}}.dump();
    return true;
}

struct DesktopFile {
    const wchar_t* name;
    int version;
    bool (*reset)(const std::string*, std::string&);
    bool recoverBackup = false;
};
void ApplyDesktopFile(const fs::path& root, const fs::path& archive, const DesktopFile& file) {
    const auto path = root / file.name;
    const auto done = archive / (std::wstring(file.name) + L".done");
    if (Exists(done)) {
        if (Read(done, 8) != "1") throw std::runtime_error("marker");
        return;
    }
    const auto backup = fs::path(path.wstring() + L".bak");
    const auto original = Exists(path) ? std::make_optional(Read(path)) : std::nullopt;
    std::string bytes;
    const auto convert = [&](const std::string& data) {
        Json parsed;
        try { parsed = Object(data); } catch (...) { return false; }
        // A backup from an earlier release must never downgrade a newer file.
        if (parsed.contains("version") && parsed["version"].is_number() && parsed["version"] > file.version)
            throw std::runtime_error("version");
        return file.reset(&data, bytes);
    };
    if (!original || !convert(*original)) {
        if (file.recoverBackup && Exists(backup)) {
            if (!convert(Read(backup))) throw std::runtime_error("backup");
        } else if (original || !file.reset(nullptr, bytes)) {
            throw std::runtime_error("schema");
        }
    }
    if (!bytes.empty() && original != bytes) {
        const auto saved = archive / file.name;
        if (original && !Exists(saved)) WriteNew(saved, *original);
        if (original && Read(saved) != *original) throw std::runtime_error("conflict");
        const auto temp = archive / (std::wstring(file.name) + L".tmp");
        if (Exists(temp)) {
            // A prior process may have stopped before publishing this file.
            Read(temp);
            if (!DeleteFileW(temp.c_str())) throw std::runtime_error("temporary");
        }
        WriteNew(temp, bytes);
        if ((original && Read(path) != *original) ||
            !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH | (original ? MOVEFILE_REPLACE_EXISTING : 0)))
            throw std::runtime_error("replace");
    }
    WriteNew(done, "1");
}
bool DurableAccount(const fs::path& root) {
    Directory(root, false);
    for (const auto* name : {L"account.credentials", L"account.device", L"wallpaper-quota.dat"}) {
        const auto file = root / name;
        if (!Exists(file)) continue;
        // Preserve even damaged durable state. The normal account adapter owns
        // validation and its error UI, and must never silently switch identities.
        const auto attributes = GetFileAttributesW(file.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            throw std::runtime_error("account-path");
        return true;
    }
    return false;
}
fs::path ReadAccountMarker(const fs::path& marker) {
    const auto doc = Object(Read(marker, 65536), 65536);
    if (doc.size() != 2 || !doc.contains("version") || doc["version"] != 1 ||
        !doc.contains("root") || !doc["root"].is_string()) throw std::runtime_error("marker-invalid");
    const auto root = Absolute(fs::u8path(doc["root"].get<std::string>()));
    Directory(root, false);
    return root;
}
void SelectAccount(const UpgradeProfilePaths& paths, UpgradeProfileResult& result) {
    const auto settings = Absolute(paths.identityRoot.empty() ? paths.settingsRoot : paths.identityRoot);
    Directory(settings, true);
    const auto marker = settings / AccountMarker;
    if (Exists(marker)) {
        result.selectedAccountRoot = ReadAccountMarker(marker);
        return;
    }
    const auto current = Absolute(paths.remakeAccountRoot);
    fs::path selected = current;
    const bool hasCurrent = DurableAccount(current);
    if (!hasCurrent && paths.legacyAccountUnavailable) throw std::runtime_error("account-unavailable");
    if (!hasCurrent && !paths.legacyAccountRoot.empty()) {
        const auto old = Absolute(paths.legacyAccountRoot);
        if (DurableAccount(old)) selected = old;
    }
    const auto temporary = settings / (std::wstring(AccountMarker) + L".pending-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    WriteNew(temporary, Json{{"version", 1}, {"root", selected.u8string()}}.dump());
    if (!MoveFileExW(temporary.c_str(), marker.c_str(), MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        if (!Exists(marker)) throw std::runtime_error("marker-write");
        selected = ReadAccountMarker(marker);
    }
    result.selectedAccountRoot = selected;
}
}
bool ApplyDesktopDefaults120(const fs::path& settingsRoot, UpgradeProfileResult& profile) noexcept {
    try {
        const auto root = Absolute(settingsRoot);
        const auto archive = root / DesktopArchive;
        Directory(archive, false);
        const auto complete = archive / L"complete";
        if (Exists(complete)) return Read(complete, 8) == "1";
        Directory(archive, true);
        constexpr DesktopFile files[] = {
            {L"dock.json", 1, ResetDock, true}, {L"taskbar.json", 2, ResetTaskbar},
            {L"desktop-icons.json", 1, ResetIcons, true}, {L"menu-bar.json", menu_bar::PreferencesVersion, ResetMenu},
            {L"dynamic-island.json", 2, ResetIsland, true}, {L"dynamic-island-display.json", 1, ResetIslandDisplay},
            {L"materials.json", 1, ResetMaterials}
        };
        bool ok = true;
        for (const auto& file : files) {
            if (!profile.CanRestore(file.name)) {
                ok = false;
                continue;
            }
            try { ApplyDesktopFile(root, archive, file); }
            catch (...) {
                ok = false;
                profile.deferredSettings.insert(file.name);
            }
        }
        if (ok) WriteNew(complete, "1");
        return ok;
    } catch (...) { return false; }
}
bool InstallFactoryProfile(const fs::path& settingsRoot, const fs::path& wallpaperRoot,
                           const fs::path& factoryRoot) noexcept {
    try {
        const auto root = Absolute(settingsRoot);
        const auto wallpapers = Absolute(wallpaperRoot);
        const auto factory = Absolute(factoryRoot);
        // Only brand-new profiles receive packaged defaults. Upgrades, existing
        // installs and profiles copied from an older preview keep their data.
        for (const auto* name : {L"application-settings.json", L"dock.json", L"materials.json",
                 L"dynamic-island.json", L"dynamic-island-display.json", L"desktop-clock.json",
                 L"desktop-icons.json", L"menu-bar.json", L"taskbar.json"}) {
            if (Exists(root / name)) return false;
        }
        for (const auto* name : {L"library.json", L"preferences.json"}) {
            if (Exists(wallpapers / name)) return false;
        }
        const auto templateSettings = factory / L"Settings";
        const auto manifestFile = factory / L"Wallpapers" / L"default-wallpaper.json";
        if (!Exists(templateSettings) || !Exists(manifestFile)) return false;
        const auto manifest = Object(Read(manifestFile, 65536), 65536);
        const auto id = manifest.at("id").get<std::string>();
        const auto title = manifest.at("title").get<std::string>();
        const auto file = manifest.at("file").get<std::string>();
        const auto kind = manifest.at("kind").get<std::string>();
        const auto size = manifest.at("sizeBytes").get<std::uint64_t>();
        const auto width = manifest.value("width", 0u);
        const auto height = manifest.value("height", 0u);
        if (!wallpaper::IsSafeWallpaperId(id) || id != wallpaper::BuiltinForestSnowId ||
            title.empty() || title.size() > 512 || (kind != "video" && kind != "image") ||
            file.empty() || file.find_first_of("/\\:\0", 0, 4) != std::string::npos || size == 0)
            return false;
        const auto sourceVideo = factory / L"Wallpapers" / L"media" / fs::u8path(file);
        const auto targetVideo = wallpapers / L"media" / fs::u8path(file);
        if (!Exists(sourceVideo) || Exists(targetVideo)) return false;
        std::error_code ec;
        if (fs::file_size(sourceVideo, ec) != size || ec) return false;

        // Validate every template source before writing anything, so a broken
        // package leaves the profile to the built-in defaults instead.
        struct Entry { fs::path source, target; };
        std::vector<Entry> entries;
        for (fs::recursive_directory_iterator it(templateSettings), end; it != end; ++it) {
            const auto attr = GetFileAttributesW(it->path().c_str());
            if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT))
                return false;
            if (attr & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!it->is_regular_file()) return false;
            const auto relative = it->path().lexically_relative(templateSettings);
            entries.push_back({it->path(), root / relative});
        }
        if (entries.empty()) return false;
        for (const auto& entry : entries) if (Exists(entry.target)) return false;

        Directory(wallpapers / L"media", true);
        if (!CopyFileW(sourceVideo.c_str(), targetVideo.c_str(), TRUE)) throw std::runtime_error("copy");
        if (fs::file_size(targetVideo, ec) != size || ec) return false;
        for (const auto& entry : entries) {
            Directory(entry.target.parent_path(), true);
            if (!CopyFileW(entry.source.c_str(), entry.target.c_str(), TRUE))
                throw std::runtime_error("copy");
        }
        // Match the markers written by the default-reset passes so neither the
        // shell defaults nor the widget store overwrites the factory choices.
        WriteNew(root / L"desktop-defaults-120-v1-shell" / L"complete", "1");
        WriteNew(root / L"Widgets" / L"desktop-defaults-120-v1" / L"complete", "1\n");

        Json item = Json::object();
        item["id"] = id; item["title"] = title; item["kind"] = kind;
        item["thumbnailUrl"] = ""; item["downloadUrl"] = "";
        item["width"] = width; item["height"] = height;
        item["sizeBytes"] = size; item["sha256"] = "";
        Json record = Json::object();
        record["item"] = item; record["file"] = file;
        record["imported"] = true; record["protectedMedia"] = false;
        Json library = Json::object();
        library["version"] = 1; library["items"] = Json::array({record});
        WriteNew(wallpapers / L"library.json", library.dump(2));
        WriteNew(wallpapers / L"default-wallpaper-pending.json",
            Json{{"version", 1}, {"id", id}}.dump());
        return true;
    } catch (...) { return false; }
}
UpgradeProfileResult PrepareUpgradeProfile(const UpgradeProfilePaths& paths) noexcept {
    UpgradeProfileResult result;
    try { ImportSettings(paths, result); }
    catch (const std::exception& error) { result.settingsError = error.what(); }
    catch (...) { result.settingsError = "settings-import"; }
    // The local client passes no account roots and must not probe legacy accounts.
    try { if (!paths.remakeAccountRoot.empty()) SelectAccount(paths, result); }
    catch (const std::exception& error) { result.accountError = error.what(); }
    catch (...) { result.accountError = "account-selection"; }
    result.ok = result.settingsError.empty() && result.accountError.empty();
    return result;
}
}
