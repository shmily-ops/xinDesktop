#include "apps/settings-shell/widgets/desktop_widget_store.h"
#include "apps/settings-shell/widgets/desktop_defaults.h"
#include "core/calendar/calendar_preferences_codec.h"
#include "core/organizer/organizer_store.h"
#include "core/spectrum/spectrum.h"
#include "core/weather/weather_preferences.h"
#include "platform/windows/organizer/organizer_text.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <string_view>

namespace lume::remake {
namespace {
namespace fs = std::filesystem;
using Widget = DesktopWidgetComponent;

bool ResetWindow(Widget kind, const std::string& bytes, std::string& output, bool& enabled) {
    switch (kind) {
    case Widget::Calendar: {
        calendar::CalendarPreferencesCodec codec;
        calendar::Preferences previous;
        if (!codec.Decode(bytes, previous)) return false;
        enabled = previous.enabled;
        // Events live in the separate task database, not the calendar profiles.
        return codec.Encode(calendar::Preferences{}, output);
    }
    case Widget::Weather: {
        weather::Preferences previous, next;
        if (!weather::DecodePreferences(bytes, previous)) return false;
        enabled = previous.window.enabled;
        next.city = previous.city;
        return weather::EncodePreferences(next, output);
    }
    case Widget::Spectrum: {
        spectrum::Preferences previous;
        if (!spectrum::DecodePreferences(bytes, previous)) return false;
        enabled = previous.window.enabled;
        return spectrum::EncodePreferences(spectrum::Preferences{}, output);
    }
    case Widget::Organizer: {
        organizer::State state;
        if (!organizer::Decode(bytes, state, platform::windows::OrganizerPathKey)) return false;
        const auto* main = organizer::Find(state, organizer::DefaultCollectionId);
        if (!main) return false;
        enabled = main->enabled;
        for (auto& box : state.collections) {
            // Only the default collection is the master switch. Turning off
            // every host would make the user's other collections inaccessible.
            box.enabled = box.id != organizer::DefaultCollectionId;
            box.bounds.reset();
            box.locked = box.transparent = box.acrylic = false;
            box.frosted = true;
            box.iconScale = 100;
            box.iconSpacing = organizer::DefaultIconSpacing;
            box.showNames = true;
            box.mode = organizer::Mode::Expanded;
            box.layout = organizer::Layout::Icons;
            box.accent = organizer::Accent::None;
            box.textColor = 0xffffff;
            box.active.clear();
            box.glassSlot = 0;
        }
        state.newEntries.enabled = organizer::NewEntries{}.enabled;
        return organizer::Encode(state, output);
    }
    default: {
        constexpr auto limits = widget::DesktopWidgetLimits({400, 190, 152, 152, 720, 720});
        widget::Preferences previous;
        if (!widget::Decode(bytes, previous, limits)) return false;
        enabled = previous.enabled;
        return widget::Encode(widget::Defaults(limits), output, limits);
    }
    }
}

void ResetLook(desktop_defaults::Migration& plan, const fs::path& path, Widget kind) {
    const std::size_t limit = kind == Widget::Moments ? 256 * 1024 : kind == Widget::Countdown ? 8192 : 4096;
    auto bytes = plan.Read(path, limit);
    if (!bytes) return;
    auto look = nlohmann::json::parse(*bytes, nullptr, false);
    if (!look.is_object()) throw desktop_defaults::UnsupportedProfile{};
    const auto version = look.find("version");
    if (version != look.end() && (!version->is_number_integer() ||
        (*version != 1 && (kind != Widget::Pomodoro || *version != 2)))) throw desktop_defaults::UnsupportedProfile{};
    // Keep photo lists and playback choices, countdown events, timer settings
    // and completion history. Only the display keys return to their defaults.
    look["style"] = 1;
    if (kind != Widget::Moments) {
        look["color"] = 0xffffff;
        look["alpha"] = 255;
    }
    if (kind == Widget::Countdown) {
        look["accent"] = 0xffffff;
        look["accentAlpha"] = 255;
    }
    auto output = look.dump();
    if (output.size() > limit) throw desktop_defaults::UnsupportedProfile{};
    plan.Change(path, std::move(bytes), std::move(output));
}

bool ResetDesktopDefaults(const fs::path& root, std::set<Widget>* deferred) {
    if (deferred) deferred->clear();
    desktop_defaults::Migration plan(root);
    if (plan.Complete()) return true;
    for (const auto& file : WidgetFiles) {
        const auto base = root / file.filename;
        const auto kind = file.component;
        const int slots = kind == Widget::TodayTodo ? 32 : kind == Widget::Organizer ? 1 : 16;
        const bool ready = plan.TryGroup(file.filename, [&] {
            plan.Group(base, slots, [kind](const auto& bytes, auto& output, bool& enabled) {
                return ResetWindow(kind, bytes, output, enabled);
            }, kind == Widget::TodayTodo, kind == Widget::Organizer ? organizer::MaxStateBytes : 8192);
            if (!file.extra) return;
            for (int slot = 0; slot < slots; ++slot) {
                auto path = base;
                if (slot) path += ".instance-" + std::to_string(slot) + ".json";
                path += file.extra;
                ResetLook(plan, path, kind);
            }
        });
        if (!ready && deferred) deferred->insert(kind);
    }
    return plan.Commit();
}

// Fresh preview profiles already have Widgets/desktop-defaults-120-v1/complete.
// Claim only a group which actually has content. This also prevents a second
// import after the user clears that content in the new application.
bool Directory(const fs::path& path) {
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status)) return false;
    if (!fs::is_directory(status) || (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("invalid widget directory");
    return true;
}

bool Quarantine(std::wstring_view suffix) {
    if (suffix == L".corrupt") return true;
    constexpr std::wstring_view prefix = L".corrupt.";
    return suffix.size() > prefix.size() && suffix.substr(0, prefix.size()) == prefix &&
        suffix.find_first_not_of(L"0123456789", prefix.size()) == suffix.npos;
}

bool Generation(std::wstring_view name, std::wstring_view base) {
    if (name.substr(0, base.size()) != base) return false;
    const auto suffix = name.substr(base.size());
    return suffix.empty() || suffix == L".bak" || Quarantine(suffix);
}

fs::path Pending(const fs::path& root, const wchar_t* group) {
    return root / (std::wstring(group) + L".pending-" + std::to_wstring(GetCurrentProcessId()) +
                   L"-" + std::to_wstring(GetTickCount64()));
}

bool ImportOrganizer(const fs::path& root, const fs::path& legacy, bool unavailable) {
    const auto done = root / "legacy-organizer-120.done";
    if (Directory(done)) return true;
    constexpr auto name = L"organizer-preferences.json";
    const auto archive = root / "desktop-defaults-120-v1";
    for (const auto& folder : {root, archive}) {
        for (const auto& entry : fs::directory_iterator(folder)) {
            if (Generation(entry.path().filename().wstring(), name))
                return fs::create_directory(done) || Directory(done);
        }
    }
    if (unavailable) return false;
    if (!legacy.is_absolute() || !Directory(legacy)) return true;

    // Normalize *before* publication so a late import never revives an old
    // window, even if desktop defaults were completed on a previous launch.
    desktop_defaults::Migration files(root);
    const auto source = legacy / name;
    auto bytes = files.Read(source, organizer::MaxStateBytes);
    std::string converted;
    bool enabled = false;
    if (!bytes || !ResetWindow(Widget::Organizer, *bytes, converted, enabled)) {
        if (bytes && nlohmann::json::accept(*bytes)) return false;
        const auto backup = files.Read(legacy / L"organizer-preferences.json.bak", organizer::MaxStateBytes);
        if (!backup) return !bytes;
        if (!ResetWindow(Widget::Organizer, *backup, converted, enabled)) return false;
    }
    const auto pending = Pending(root, L"organizer-import");
    const auto target = root / name;
    if (fs::exists(fs::symlink_status(pending))) return false;
    platform::windows::LocalSettingsFileStore store;
    if (!store.Write(pending.u8string(), converted) ||
        !MoveFileExW(pending.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
        store.Remove(pending.u8string());
        return false;
    }
    return fs::create_directory(done) || Directory(done);
}

bool ImportTodos(const fs::path& root, const fs::path& legacy, bool unavailable) {
    const auto done = root / "legacy-todos-120.done";
    const auto target = root / "todo-data/local";
    const bool claimed = Directory(done);
    const auto saved = target.parent_path() / "local.pre-120-ledger";
    const bool parentExists = Directory(target.parent_path());
    // Resume an interruption between saving the preview ledger and publishing
    // the database. Neither rename is allowed to replace a concurrent writer.
    if (!claimed && parentExists && !Directory(target) && Directory(saved) &&
        !MoveFileExW(saved.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) return false;
    const bool exists = parentExists && Directory(target);
    if (exists && !fs::exists(target / "todo-data.json") && !fs::exists(target / "todo-data.json.bak") &&
        !fs::exists(target / "todo-data.json.corrupt")) {
        // The repository only recognizes the unnumbered quarantine sentinel.
        // A preview may have kept only numbered copies. Leave them untouched
        // and prevent an empty writable session while the source is missing.
        for (const auto& entry : fs::directory_iterator(target)) {
            const auto name = entry.path().filename().wstring();
            if (Generation(name, L"todo-data.json") && name.find(L".corrupt.") != name.npos)
                return false;
        }
    }
    if (claimed) return true;
    bool ledgerOnly = false;
    if (exists) {
        for (const auto& entry : fs::directory_iterator(target)) {
            // Earlier previews could copy just the reminder ledger. That is
            // not a task generation; a database, outbox or quarantine is.
            if (!Generation(entry.path().filename().wstring(), L"reminder-ledger.json"))
                return fs::create_directory(done) || Directory(done);
            if (!fs::is_regular_file(entry.symlink_status())) return false;
            ledgerOnly = true;
        }
    }
    if (unavailable) return false;
    const auto source = legacy / "todo-data/local";
    if (!legacy.is_absolute() || !Directory(legacy) || !Directory(source.parent_path()) || !Directory(source))
        return true;
    std::vector<fs::path> names;
    std::optional<fs::path> quarantined;
    bool hasTasks = false;
    for (const auto& entry : fs::directory_iterator(source)) {
        const auto name = entry.path().filename().wstring();
        const bool task = Generation(name, L"todo-data.json");
        if (task || Generation(name, L"todo-outbox.json")) hasTasks = true;
        else if (ledgerOnly || !Generation(name, L"reminder-ledger.json")) continue;
        if (!fs::is_regular_file(entry.symlink_status())) return false;
        if (task && name.find(L".corrupt.") != name.npos) quarantined = name;
        names.emplace_back(name);
    }
    if (!hasTasks) return true;

    // Stage every file before exposing the generation to TodoRepository.
    // Opening an empty preview task page may already have made local/.
    fs::create_directories(target.parent_path());
    const auto pending = Pending(target.parent_path(), L"local");
    if (!fs::create_directory(pending)) return false;
    bool savedLedger = false;
    try {
        for (const auto& name : names) fs::copy_file(source / name, pending / name);
        // The repository checks the unnumbered sentinel on a subsequent boot.
        if (quarantined && !fs::exists(pending / "todo-data.json.corrupt"))
            fs::copy_file(pending / *quarantined, pending / "todo-data.json.corrupt");
        if (ledgerOnly) {
            savedLedger = MoveFileExW(target.c_str(), saved.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
            if (!savedLedger) throw std::runtime_error("cannot preserve reminder history");
            for (const auto& entry : fs::directory_iterator(saved)) {
                const auto name = entry.path().filename();
                if (!Generation(name.wstring(), L"reminder-ledger.json") || !fs::is_regular_file(entry.symlink_status()))
                    throw std::runtime_error("task directory changed");
                names.push_back(name);
                fs::copy_file(entry.path(), pending / name);
            }
        } else if (exists && !RemoveDirectoryW(target.c_str())) throw std::runtime_error("task directory changed");
        if (!MoveFileExW(pending.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("cannot publish tasks");
    } catch (...) {
        if (savedLedger) MoveFileExW(saved.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH);
        std::error_code ignored;
        for (const auto& name : names) fs::remove(pending / name, ignored);
        fs::remove(pending / "todo-data.json.corrupt", ignored);
        fs::remove(pending, ignored);
        return false;
    }
    return fs::create_directory(done) || Directory(done);
}
} // namespace

bool InitializeWidgetStore(const fs::path& directory, const fs::path& legacy, std::set<DesktopWidgetComponent>* deferred,
                           bool legacyUnavailable, bool* todosUnavailable) {
    if (!directory.is_absolute() || directory.filename().empty()) return false;
    if (!Directory(directory)) fs::create_directories(directory);
    if (!ResetDesktopDefaults(directory, deferred)) return false;
    bool organizerReady = false, todosReady = false;
    try { organizerReady = ImportOrganizer(directory, legacy, legacyUnavailable); }
    catch (const std::exception&) { /* Retry this group on the next launch. */ }
    try { todosReady = ImportTodos(directory, legacy, legacyUnavailable); }
    catch (const std::exception&) { /* Leave task storage read-only until retry. */ }
    if (!organizerReady && deferred) deferred->insert(Widget::Organizer);
    if (todosUnavailable) *todosUnavailable = !todosReady;
    return (organizerReady || deferred != nullptr) && (todosReady || todosUnavailable != nullptr);
}
} // namespace lume::remake
