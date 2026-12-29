#include "apps/settings-shell/mouse/mouse_appearance_controller.h"
#include "apps/settings-shell/mouse/mouse_cursor_packs.h"
#include "vendor/nlohmann/json.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using namespace lume::remake::mouse;
namespace fs = std::filesystem;

constexpr std::array<const wchar_t*, 17> Roles{
    L"Arrow", L"Help", L"AppStarting", L"Wait", L"Crosshair", L"IBeam",
    L"NWPen", L"No", L"SizeNS", L"SizeWE", L"SizeNWSE", L"SizeNESW",
    L"SizeAll", L"UpArrow", L"Hand", L"Pin", L"Person"
};
constexpr std::array<const wchar_t*, 17> Files{
    L"Black Bow tooth - normal select", L"help select", L"working in background",
    L"Black Bow tooth - busy", L"Black Bow tooth - precision select", L"text select",
    L"Black Bow tooth - handwritting", L"unavailable", L"vertical resize",
    L"horizontal resize", L"diagonal resize 1", L"diagonal resize 2",
    L"Black Bow tooth - move", L"Black Bow tooth - alternate select",
    L"Black Bow tooth - link select", L"location select", L"person select"
};
constexpr std::array<unsigned, 4> PointerSizes{32, 96, 144, 256};
constexpr std::size_t LegacySnapshotCountForTest = 18;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

RegistryValue StringValue(const std::wstring& value) {
    RegistryValue result;
    result.type = REG_SZ;
    result.bytes.resize((value.size() + 1) * sizeof(wchar_t));
    std::memcpy(result.bytes.data(), value.c_str(), result.bytes.size());
    return result;
}

RegistryValue DwordValue(std::uint32_t value) {
    RegistryValue result;
    result.type = REG_DWORD;
    result.bytes.resize(sizeof(value));
    std::memcpy(result.bytes.data(), &value, sizeof(value));
    return result;
}

std::uint32_t ReadDwordValue(const RegistryValue& value) {
    Check(value.type == REG_DWORD && value.bytes.size() == sizeof(std::uint32_t), "registry DWORD type");
    std::uint32_t result = 0;
    std::memcpy(&result, value.bytes.data(), sizeof(result));
    return result;
}

std::uint32_t ReadBinaryDword(const RegistryValue& value) {
    Check(value.type == REG_BINARY && value.bytes.size() == sizeof(std::uint32_t),
        "saved DWORD binary type");
    std::uint32_t result = 0;
    std::memcpy(&result, value.bytes.data(), sizeof(result));
    return result;
}

std::wstring ReadStringValue(const RegistryValue& value) {
    Check(value.type == REG_SZ && value.bytes.size() >= sizeof(wchar_t) &&
        value.bytes.size() % sizeof(wchar_t) == 0, "registry string type");
    std::wstring text(value.bytes.size() / sizeof(wchar_t), L'\0');
    std::memcpy(text.data(), value.bytes.data(), value.bytes.size());
    Check(text.back() == L'\0', "registry string termination");
    text.pop_back();
    return text;
}

class FakeCursorRegistry final : public CursorRegistry {
public:
    bool Read(const std::wstring& key, const std::wstring& name,
        std::optional<RegistryValue>& value) const override {
        if (failRead && key == failedKey && name == failedName) return false;
        const auto found = values.find({key, name});
        value = found == values.end() ? std::nullopt : std::optional<RegistryValue>(found->second);
        return true;
    }
    bool Write(const std::wstring& key, const std::wstring& name,
        const RegistryValue& value) override {
        keys.insert(key);
        if (failNextWrite && key == failedKey && name == failedName) {
            failNextWrite = false;
            return false;
        }
        if (rejectWrite && rejectWrite(key, name, value)) return false;
        values[{key, name}] = value;
        return true;
    }
    bool Remove(const std::wstring& key, const std::wstring& name) override {
        values.erase({key, name});
        return true;
    }
    bool EnsureKey(const std::wstring& key) override {
        keys.insert(key);
        return true;
    }
    bool RemoveTree(const std::wstring& key) override {
        if (failRemoveTree) return false;
        keys.erase(key);
        for (auto it = values.begin(); it != values.end();) {
            if (it->first.first == key) it = values.erase(it);
            else ++it;
        }
        return true;
    }
    bool RefreshCursors() override {
        ++refreshCount;
        if (failNextRefresh) {
            failNextRefresh = false;
            return false;
        }
        return true;
    }
    bool ApplySize(unsigned size, std::optional<Theme> theme) override {
        appliedSizes.push_back(size);
        appliedTheme = theme;
        if (failNextApplySize) {
            failNextApplySize = false;
            return false;
        }
        return true;
    }
    unsigned CursorSize() const override { return cursorSize; }

    std::map<std::pair<std::wstring, std::wstring>, RegistryValue> values;
    std::set<std::wstring> keys;
    std::vector<unsigned> appliedSizes;
    std::optional<Theme> appliedTheme;
    std::wstring failedKey, failedName;
    unsigned cursorSize = 96;
    unsigned refreshCount = 0;
    bool failNextWrite = false;
    bool failNextRefresh = false;
    bool failNextApplySize = false;
    bool failRead = false;
    bool failRemoveTree = false;
    std::function<bool(const std::wstring&, const std::wstring&, const RegistryValue&)> rejectWrite;
};

void WriteFile(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    Check(static_cast<bool>(output), "create isolated cursor asset");
    output << content;
    Check(static_cast<bool>(output), "write isolated cursor asset");
}

void Seed(FakeCursorRegistry& registry, const std::wstring& key) {
    registry.Write(key, L"", StringValue(L"Windows default"));
    for (const auto* role : Roles)
        registry.Write(key, role, StringValue(std::wstring(L"C:\\Windows\\Cursors\\") + role + L".cur"));
}

void WriteBowAssets(const fs::path& source) {
    for (const auto size : PointerSizes) {
        const auto variant = size == 32 ? L"32-48-64" : size == 96 ? L"72-96-128" : L"256";
        for (const auto* file : Files)
            WriteFile(source / L"black-bow" / variant /
                (std::wstring(file) + L"_" + variant + L".ani"), "bow");
    }
}


fs::path ResolveTestCursorFile(const wchar_t* pattern, unsigned size) {
    if (!pattern || !*pattern) return {};
    const std::wstring group = size <= 64 ? L"32-48-64" : size <= 128 ? L"72-96-128" : L"256";
    std::wstring relative(pattern);
    std::size_t at = 0;
    while ((at = relative.find(L"{variant}", at)) != std::wstring::npos) {
        relative.replace(at, 9, group);
        at += group.size();
    }
    return fs::path(relative).make_preferred();
}

void WriteDefinitionAssets(const fs::path& source, std::size_t themeIndex) {
    const auto& pack = detail::CursorPacks.at(themeIndex);
    for (const unsigned size : {32u, 96u, 256u})
        for (const auto& role : pack.roles) {
            const auto relative = ResolveTestCursorFile(role.file, size);
            if (!relative.empty()) WriteFile(source / pack.directory / relative, "cursor fixture");
        }
}

void CheckOriginal(FakeCursorRegistry& registry, const std::wstring& key) {
    std::optional<RegistryValue> value;
    Check(registry.Read(key, L"", value) && value &&
        ReadStringValue(*value) == L"Windows default", "restore scheme name");
    for (const auto* role : Roles) {
        Check(registry.Read(key, role, value) && value &&
            ReadStringValue(*value) == std::wstring(L"C:\\Windows\\Cursors\\") + role + L".cur",
            "restore original cursor role");
    }
    Check(registry.Read(key, L"CursorBaseSize", value) && !value,
        "restore an originally absent pointer base size");
}

void CheckOriginalWithSize(FakeCursorRegistry& registry, const std::wstring& key, unsigned size) {
    std::optional<RegistryValue> value;
    Check(registry.Read(key, L"", value) && value &&
        ReadStringValue(*value) == L"Windows default", "restore scheme name with explicit size");
    for (const auto* role : Roles)
        Check(registry.Read(key, role, value) && value &&
            ReadStringValue(*value) == std::wstring(L"C:\\Windows\\Cursors\\") + role + L".cur",
            "restore original cursor role with explicit size");
    Check(registry.Read(key, L"CursorBaseSize", value) && value &&
        ReadDwordValue(*value) == size, "restore explicit cursor base size");
}

fs::path TempRoot() {
    return fs::temp_directory_path() /
        (L"LumeMouseAppearance-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()));
}

void RemoveTestRoot(const fs::path& root) {
    const auto temp = fs::canonical(fs::temp_directory_path());
    const auto resolved = fs::canonical(root);
    Check(resolved.parent_path() == temp && resolved.filename().wstring().find(L"LumeMouseAppearance-") == 0 &&
        !(GetFileAttributesW(root.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT),
        "only remove the owned test directory directly below Temp");
    fs::remove_all(resolved);
}

void CheckThemeApplyAndRestore(const fs::path& root) {
    const auto source = root / L"source";
    const auto user = root / L"user" / L"Cursors";
    const std::wstring cursorKey = L"Test\\Control Panel\\Cursors";
    const std::wstring restoreKey = L"Test\\LumeRemake\\MouseAppearance\\Original";

    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    WriteBowAssets(source);

    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);

    Check(controller.Apply(Theme::BlackCat), "apply black cat pointer");
    Check(controller.PointerBaseSize() == 64, "Lume default pointer size is 64");
    Check(registry.values.at({cursorKey, L"CursorBaseSize"}).type == REG_DWORD &&
        ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 64,
        "theme selection writes the Lume default when no Windows size is configured");
    Check(controller.PreviewCursorPath(Theme::BlackCat, 96) == source / L"black-cat" / L"black-cat.cur" &&
        controller.PreviewCursorPath(Theme::BlackBowTooth, 144) == source / L"black-bow" / L"256" /
            (std::wstring(Files[0]) + L"_256.ani") &&
        controller.PreviewCursorPath(Theme::BlackBowTooth, 48) ==
            source / L"black-bow" / L"32-48-64" /
                (std::wstring(Files[0]) + L"_32-48-64.ani") &&
        controller.PreviewCursorPath(Theme::BlackBowTooth, 257).empty(),
        "preview paths use the theme and supported size variants");
    Check(controller.ActiveTheme() == Theme::BlackCat && controller.CanRestoreOriginal(),
        "detect black cat and retain the original profile");
    std::optional<RegistryValue> value;
    Check(registry.Read(cursorKey, L"Arrow", value) && value &&
        ReadStringValue(*value) == (user / L"black-cat" / L"black-cat.cur").wstring(),
        "black cat replaces the main pointer");
    Check(registry.Read(cursorKey, L"Wait", value) && value &&
        ReadStringValue(*value) == L"C:\\Windows\\Cursors\\Wait.cur",
        "single cursor pack preserves other roles");

    Check(controller.Apply(Theme::BlackBowTooth), "switch to the full cursor set");
    Check(controller.ActiveTheme() == Theme::BlackBowTooth, "detect the full cursor set");
    registry.cursorSize = 32;
    Check(controller.ActiveTheme() == Theme::BlackBowTooth,
        "identify the applied size group after Windows cursor size changes");
    registry.cursorSize = 96;
    for (std::size_t i = 0; i < Roles.size(); ++i) {
        Check(registry.Read(cursorKey, Roles[i], value) && value &&
            ReadStringValue(*value) ==
                (user / L"black-bow" / L"32-48-64" /
                    (std::wstring(Files[i]) + L"_32-48-64.ani")).wstring(),
            "map each role to the selected size group");
    }
    Check(controller.RestoreOriginal() && !controller.CanRestoreOriginal(),
        "restore and clear the saved original profile");
    CheckOriginal(registry, cursorKey);
    Check(registry.refreshCount == 3, "refresh once after each successful change");
}

void CheckFailureRollsBack(const fs::path& root) {
    const auto source = root / L"failure-source";
    const auto user = root / L"failure-user" / L"Cursors";
    const std::wstring cursorKey = L"Test\\Failure\\Cursors";
    const std::wstring restoreKey = L"Test\\Failure\\MouseAppearance\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.failedKey = cursorKey;
    registry.failedName = L"Arrow";
    registry.failNextWrite = true;
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);

    Check(!controller.Apply(Theme::BlackCat), "report a registry write failure");
    CheckOriginal(registry, cursorKey);
    Check(!controller.CanRestoreOriginal(), "remove a new restore point after successful rollback");
    Check(registry.refreshCount == 1, "refresh after a failed partial write rollback");
}

void CheckRefreshFailureRollsBack(const fs::path& root) {
    const auto source = root / L"refresh-source";
    const auto user = root / L"refresh-user" / L"Cursors";
    const std::wstring cursorKey = L"Test\\Refresh\\Cursors";
    const std::wstring restoreKey = L"Test\\Refresh\\MouseAppearance\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.failNextRefresh = true;
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);

    Check(!controller.Apply(Theme::BlackCat), "report a cursor refresh failure");
    CheckOriginal(registry, cursorKey);
    Check(!controller.CanRestoreOriginal(), "remove the restore point after a clean rollback");
    Check(registry.refreshCount == 2, "retry refresh after rolling back a failed refresh");
}

void CheckRestorePointFailure(const fs::path& root) {
    const auto source = root / L"backup-source";
    const auto user = root / L"backup-user";
    const std::wstring cursorKey = L"Test\\Backup\\Cursors";
    const std::wstring restoreKey = L"Test\\Backup\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
    Check(controller.Apply(Theme::BlackCat), "establish a valid restore point");
    const auto backup = registry.values.at({restoreKey, L"data-1"});
    registry.failedKey = restoreKey;
    registry.failedName = L"version";
    registry.failRead = true;
    const auto refreshes = registry.refreshCount;
    Check(!controller.Apply(Theme::BlackCat) && controller.LastError() == Error::RestorePointUnavailable &&
        registry.refreshCount == refreshes && registry.values.at({restoreKey, L"data-1"}).bytes == backup.bytes,
        "a backup read failure never overwrites the original snapshot");
    registry.failRead = false;
    registry.Write(restoreKey, L"version", StringValue(L"invalid"));
    Check(!controller.Apply(Theme::BlackCat) && controller.LastError() == Error::RestorePointUnavailable &&
        registry.values.at({restoreKey, L"data-1"}).bytes == backup.bytes,
        "an invalid committed restore point is retained for recovery");
}

void CheckIncompleteRollback(const fs::path& root) {
    const auto source = root / L"rollback-source";
    const auto user = root / L"rollback-user";
    const std::wstring cursorKey = L"Test\\Rollback\\Cursors";
    const std::wstring restoreKey = L"Test\\Rollback\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    WriteBowAssets(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
    Check(controller.Apply(Theme::BlackBowTooth), "seed the complete theme for a failed switch");
    const auto oldHand = registry.values.at({cursorKey, L"Hand"});
    bool failScheme = true, failArrowRestore = true;
    registry.rejectWrite = [&](const auto& key, const auto& name, const RegistryValue& value) {
        if (key != cursorKey) return false;
        if (name.empty() && failScheme && value.bytes == StringValue(L"Black cat :D").bytes) {
            failScheme = false;
            return true;
        }
        if (name == L"Arrow" && !failScheme && failArrowRestore) {
            failArrowRestore = false;
            return true;
        }
        return false;
    };
    const auto refreshes = registry.refreshCount;
    Check(!controller.Apply(Theme::BlackCat) && controller.LastError() == Error::RestoreFailed,
        "report incomplete rollback explicitly");
    Check(registry.values.at({cursorKey, L"Hand"}).bytes == oldHand.bytes &&
        registry.refreshCount == refreshes + 1 && controller.CanRestoreOriginal(),
        "rollback continues after the first failed value, refreshes, and keeps the backup");
    registry.rejectWrite = {};
    Check(controller.RestoreOriginal(), "recover using the retained original snapshot");
    CheckOriginal(registry, cursorKey);
}

void CheckPathAndMissingAssets(const fs::path& root) {
    const auto originalDirectory = fs::current_path();
    const auto source = root / L"path-source";
    const auto user = root / L"path-user";
    const std::wstring cursorKey = L"Test\\Paths\\Cursors";
    const std::wstring restoreKey = L"Test\\Paths\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    fs::current_path(root);
    MouseAppearanceController controller(registry, L"path-source", L"path-user", cursorKey, restoreKey);
    fs::current_path(originalDirectory);
    Check(controller.Apply(Theme::BlackCat) && controller.ActiveTheme() == Theme::BlackCat &&
        ReadStringValue(registry.values.at({cursorKey, L"Arrow"})) ==
            (user / L"black-cat" / L"black-cat.cur").wstring(),
        "relative resource paths are resolved before the process directory changes");
    auto invalidString = StringValue((user / L"black-cat" / L"black-cat.cur").wstring());
    invalidString.bytes.push_back(0);
    invalidString.bytes.push_back(0);
    registry.Write(cursorKey, L"Arrow", invalidString);
    Check(!controller.ActiveTheme(), "reject embedded NUL registry strings");
    Check(controller.RestoreOriginal(), "restore from exact raw data after a malformed current string");
    Check(!controller.Apply(Theme::BlackBowTooth) && controller.LastError() == Error::CursorFilesUnavailable &&
        !controller.CanRestoreOriginal() && !fs::exists(user / L"black-bow"),
        "missing pack leaves the scheme unchanged and creates no partial destination folder");
    CheckOriginal(registry, cursorKey);
}

void CheckRawRestore(const fs::path& root) {
    const std::wstring cursorKey = L"Test\\Raw\\Cursors";
    const std::wstring restoreKey = L"Test\\Raw\\Original";
    const auto source = root / L"raw-source";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    auto expandable = StringValue(L"%SystemRoot%\\Cursors\\aero_arrow.cur");
    expandable.type = REG_EXPAND_SZ;
    registry.Write(cursorKey, L"Arrow", expandable);
    registry.Remove(cursorKey, L"Person");
    MouseAppearanceController controller(registry, source, root / L"raw-user", cursorKey, restoreKey);
    Check(controller.Apply(Theme::BlackCat) && controller.RestoreOriginal(),
        "apply and restore an expandable original scheme");
    const auto restored = registry.values.at({cursorKey, L"Arrow"});
    Check(restored.type == expandable.type && restored.bytes == expandable.bytes &&
        registry.values.find({cursorKey, L"Person"}) == registry.values.end(),
        "restore original registry types and absent role values exactly");
}

void CheckPointerSizeSettings(const fs::path& root) {
    const std::wstring cursorKey = L"Test\\Size\\Cursors";
    const std::wstring restoreKey = L"Test\\Size\\Original";
    const auto source = root / L"size-source";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    WriteBowAssets(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, source, root / L"size-user", cursorKey, restoreKey);
    Check(controller.PointerBaseSize() == 64,
        "an absent pointer setting shows the Lume default 64");
    Check(controller.Apply(Theme::BlackCat, 32) && controller.PointerBaseSize() == 32,
        "apply a theme with an explicitly selected pointer size");
    const auto cat = registry.values.at({cursorKey, L"Arrow"});
    Check(controller.SetPointerBaseSize(144) && controller.PointerBaseSize() == 144 &&
        registry.values.at({cursorKey, L"Arrow"}).bytes == cat.bytes,
        "changing pointer size keeps the black cat pointer");
    Check(controller.SetPointerBaseSize(48) && controller.PointerBaseSize() == 48 &&
        registry.appliedSizes.back() == 48, "accept an intermediate pointer size exactly");
    for (const unsigned invalid : {0u, 1u, 31u, 257u, 65535u})
        Check(!controller.SetPointerBaseSize(invalid) && controller.PointerBaseSize() == 48,
            "reject out-of-range base sizes without changing the active value");
    Check(controller.RestoreOriginal(), "reset pointer size with the original scheme");
    CheckOriginal(registry, cursorKey);

    Check(controller.SetPointerBaseSize(256) && controller.PointerBaseSize() == 256 &&
        controller.CanRestoreOriginal(), "save a restore point for a size-only change");
    Check(controller.RestoreOriginal(), "restore a size-only change");
    CheckOriginal(registry, cursorKey);
}

void CheckDefaultSizeSelection(const fs::path& root) {
    const auto source = root / L"default-size-source";
    const auto user = root / L"default-size-user";
    const std::wstring cursorKey = L"Test\\DefaultSize\\Cursors";
    const std::wstring restoreKey = L"Test\\DefaultSize\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    {
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
        for (const unsigned reportedSize : {32u, 96u, 256u}) {
            registry.cursorSize = reportedSize;
            Check(controller.PointerBaseSize() == 64 && controller.ReapplySavedSize() &&
                registry.appliedSizes.empty() && !controller.CanRestoreOriginal(),
                "the new default is 64 independent of the reported cursor metrics without changing Windows");
        }
        CheckOriginal(registry, cursorKey);
        Check(controller.SetPointerBaseSize(32) && controller.PointerBaseSize() == 32 &&
            registry.appliedSizes.back() == 32 && controller.CanRestoreOriginal(),
            "selecting 32 from the new 64 default explicitly saves and applies 32");
        Check(controller.RestoreOriginal() && controller.PointerBaseSize() == 64,
            "reset after selecting 32 restores the original absence instead of storing the new default");
        CheckOriginal(registry, cursorKey);
        Check(controller.Apply(Theme::BlackCat) && controller.PointerBaseSize() == 64 &&
            registry.appliedSizes.back() == 64,
            "first theme selection applies and saves the new default 64 exactly");
    }
    {
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
        Check(restarted.PointerBaseSize() == 64 && restarted.ActiveTheme() == Theme::BlackCat &&
            restarted.ReapplySavedSize() && registry.appliedSizes.back() == 64,
            "startup reapplies the saved new default after the first theme selection");
        Check(restarted.RestoreOriginal(), "restore the original scheme after default-size startup");
        CheckOriginal(registry, cursorKey);
    }
    for (const unsigned savedSize : {32u, 48u, 96u, 120u, 200u, 256u}) {
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(savedSize));
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
        Check(controller.PointerBaseSize() == 64 && !controller.CanRestoreOriginal() &&
            controller.Apply(Theme::BlackCat) && registry.appliedSizes.back() == 64 &&
            controller.PointerBaseSize() == 64, "Windows size cannot override first-use 64 px");
        Check(controller.RestoreOriginal() && controller.PointerBaseSize() == 64,
            "reset restores Windows size but returns Lume to its own default");
        CheckOriginalWithSize(registry, cursorKey, savedSize);
        Check(controller.SetPointerBaseSize(savedSize) && controller.CanRestoreOriginal(),
            "record a manual Lume selection even when it equals the current Windows size");
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
        Check(restarted.PointerBaseSize() == savedSize && restarted.Apply(Theme::BlackCat) &&
            registry.appliedSizes.back() == savedSize && restarted.PointerBaseSize() == savedSize,
            "a manual Lume selection survives restart and theme changes");
        Check(controller.RestoreOriginal(), "restore an explicit size after using the new default");
        CheckOriginalWithSize(registry, cursorKey, savedSize);
    }
}

void CheckExplicitSizePreservationAndBowRemap(const fs::path& root) {
    const std::wstring cursorKey = L"Test\\BowSize\\Cursors";
    const std::wstring restoreKey = L"Test\\BowSize\\Original";
    const auto source = root / L"bow-size-source";
    const auto user = root / L"bow-size-user";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    WriteBowAssets(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(144));
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
    Check(controller.SetPointerBaseSize(144) && controller.Apply(Theme::BlackBowTooth) &&
        controller.PointerBaseSize() == 144, "theme selection preserves a manual Lume size");
    Check(ReadStringValue(registry.values.at({cursorKey, L"Arrow"})) ==
        (user / L"black-bow" / L"256" / (std::wstring(Files[0]) + L"_256.ani")).wstring(),
        "144 uses the large cursor pack");
    Check(controller.SetPointerBaseSize(32) && controller.ActiveTheme() == Theme::BlackBowTooth &&
        ReadStringValue(registry.values.at({cursorKey, L"Arrow"})) ==
            (user / L"black-bow" / L"32-48-64" /
                (std::wstring(Files[0]) + L"_32-48-64.ani")).wstring(),
        "resizing an active black bow theme remaps its cursor files");
    Check(controller.SetPointerBaseSize(96) && controller.ActiveTheme() == Theme::BlackBowTooth &&
        ReadStringValue(registry.values.at({cursorKey, L"Arrow"})) ==
            (user / L"black-bow" / L"72-96-128" /
                (std::wstring(Files[0]) + L"_72-96-128.ani")).wstring(),
        "resize back to the medium cursor pack");
    Check(controller.RestoreOriginal() && ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 144,
        "restore the original explicit size after resizing a theme");
    CheckOriginalWithSize(registry, cursorKey, 144);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(144));
    Check(controller.Apply(Theme::BlackCat, 144) && controller.PointerBaseSize() == 144,
        "black cat accepts an explicit size when the theme is selected");
    Check(controller.RestoreOriginal() && ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 144,
        "restore an explicitly configured size after the black cat theme");
    CheckOriginalWithSize(registry, cursorKey, 144);
}



void CheckLegacyRestorePointMigration(const fs::path& root) {
    const std::wstring cursorKey = L"Test\\Legacy\\Cursors";
    const std::wstring restoreKey = L"Test\\Legacy\\Original";
    const auto source = root / L"legacy-source";
    const auto user = root / L"legacy-user";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    WriteBowAssets(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(144));

    // Version 1 stored the default value and 17 role values, without CursorBaseSize.
    for (std::size_t index = 0; index < LegacySnapshotCountForTest; ++index) {
        const std::wstring name = index == 0 ? L"" : Roles[index - 1];
        std::optional<RegistryValue> value;
        Check(registry.Read(cursorKey, name, value), "read the old scheme fixture");
        Check(registry.Write(restoreKey, L"present-" + std::to_wstring(index),
                DwordValue(value ? 1u : 0u)) &&
            registry.Write(restoreKey, L"type-" + std::to_wstring(index),
                DwordValue(value ? value->type : 0u)),
            "write old restore metadata");
        if (value) {
            RegistryValue data{REG_BINARY, value->bytes};
            Check(registry.Write(restoreKey, L"data-" + std::to_wstring(index), data),
                "write old restore data");
        }
    }
    Check(registry.Write(restoreKey, L"version", DwordValue(1)), "commit the version 1 restore point");
    const auto savedArrow = registry.values.at({restoreKey, L"data-1"});
    registry.Write(cursorKey, L"Arrow", StringValue((user / L"black-cat" / L"black-cat.cur").wstring()));
    registry.Write(cursorKey, L"", StringValue(L"Black cat :D"));

    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
    registry.failedKey = restoreKey;
    registry.failedName = L"version";
    registry.failNextWrite = true;
    const auto refreshes = registry.refreshCount;
    Check(!controller.CanRestoreOriginal() &&
        ReadDwordValue(registry.values.at({restoreKey, L"version"})) == 1 &&
        registry.values.at({restoreKey, L"data-1"}).bytes == savedArrow.bytes &&
        registry.refreshCount == refreshes,
        "a failed migration commit keeps the valid version 1 backup and never refreshes");
    Check(controller.CanRestoreOriginal() &&
        ReadDwordValue(registry.values.at({restoreKey, L"version"})) == 2,
        "retry a failed legacy migration without losing the original scheme");
    Check(controller.Apply(Theme::BlackBowTooth, 32) &&
        ReadDwordValue(registry.values.at({restoreKey, L"version"})) == 2,
        "upgrade a version 1 restore point on first use");
    Check(registry.values.at({restoreKey, L"data-1"}).bytes == savedArrow.bytes &&
        ReadDwordValue(registry.values.at({restoreKey, L"present-18"})) == 1 &&
        ReadDwordValue(registry.values.at({restoreKey, L"type-18"})) == REG_DWORD &&
        ReadBinaryDword(registry.values.at({restoreKey, L"data-18"})) == 144,
        "append the current explicit pointer size without changing legacy backup data");
    Check(controller.RestoreOriginal() && ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 144,
        "restore the migrated legacy scheme and captured size");
    CheckOriginalWithSize(registry, cursorKey, 144);
}

void CheckPointerSizeWriteAndRefreshFailure(const fs::path& root) {
    const std::wstring cursorKey = L"Test\\SizeFailure\\Cursors";
    const std::wstring restoreKey = L"Test\\SizeFailure\\Original";
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, root / L"missing", root / L"size-failure-user",
        cursorKey, restoreKey);
    Check(controller.PointerBaseSize() == 64 && registry.refreshCount == 0 && !controller.CanRestoreOriginal(),
        "reading the default 64 does not write a setting or create a recovery point");
    registry.failedKey = cursorKey;
    registry.failedName = L"CursorBaseSize";
    registry.failNextWrite = true;
    Check(!controller.SetPointerBaseSize(96) && controller.LastError() == Error::ApplyFailed &&
        registry.values.find({cursorKey, L"CursorBaseSize"}) == registry.values.end() &&
        !controller.CanRestoreOriginal(),
        "a base-size registry failure restores all settings and removes a new backup");
    registry.failedKey.clear();
    registry.failedName.clear();
    registry.failNextRefresh = true;
    Check(!controller.SetPointerBaseSize(144) && controller.LastError() == Error::RefreshFailed &&
        registry.values.find({cursorKey, L"CursorBaseSize"}) == registry.values.end() &&
        !controller.CanRestoreOriginal() && registry.refreshCount == 3,
        "a refresh failure rolls back the base size and refreshes the restored settings");
    Check(controller.SetPointerBaseSize(64) && registry.refreshCount == 4 &&
        ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 64 &&
        controller.CanRestoreOriginal(),
        "explicitly selecting the Lume default 64 writes and refreshes an unconfigured Windows value");
    const auto refreshes = registry.refreshCount;
    Check(controller.SetPointerBaseSize(64) && registry.refreshCount == refreshes,
        "selecting an already explicit pointer size does not refresh");
    Check(controller.RestoreOriginal() && controller.PointerBaseSize() == 64 &&
        !controller.CanRestoreOriginal(), "reset restores the original absence and shows the Lume default");
    CheckOriginal(registry, cursorKey);
}

void CheckActualSizeApplicationAndRestore(const fs::path& root) {
    const auto source = root / L"actual-size-source";
    const std::wstring cursorKey = L"Test\\ActualSize\\Cursors";
    const std::wstring restoreKey = L"Test\\ActualSize\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(32));
    MouseAppearanceController controller(registry, source, root / L"actual-size-user",
        cursorKey, restoreKey);

    Check(controller.Apply(Theme::BlackCat, 96) &&
        registry.appliedSizes == std::vector<unsigned>{96} && registry.appliedTheme == Theme::BlackCat,
        "applying a theme changes the live cursor to its explicit size");
    Check(controller.SetPointerBaseSize(144) &&
        registry.appliedSizes == std::vector<unsigned>({96, 144}) && registry.appliedTheme == Theme::BlackCat,
        "changing the size applies the accepted size to the live cursor");
    const auto count = registry.appliedSizes.size();
    Check(controller.SetPointerBaseSize(144) && registry.appliedSizes.size() == count,
        "an unchanged explicit size does not reapply the live cursor");
    Check(controller.RestoreOriginal() &&
        registry.appliedSizes == std::vector<unsigned>({96, 144, 32}) &&
        !registry.appliedTheme && !controller.CanRestoreOriginal(),
        "reset reapplies the original explicit size before removing its recovery point");
    CheckOriginalWithSize(registry, cursorKey, 32);
}

void CheckActualSizeFailureRollsBack(const fs::path& root) {
    const auto source = root / L"actual-size-failure-source";
    const std::wstring cursorKey = L"Test\\ActualSizeFailure\\Cursors";
    const std::wstring restoreKey = L"Test\\ActualSizeFailure\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(144));
    MouseAppearanceController controller(registry, source, root / L"actual-size-failure-user",
        cursorKey, restoreKey);

    registry.failNextApplySize = true;
    Check(!controller.Apply(Theme::BlackCat, 96) &&
        controller.LastError() == Error::RefreshFailed &&
        registry.appliedSizes == std::vector<unsigned>({96, 144}) &&
        !registry.appliedTheme && !controller.CanRestoreOriginal(),
        "a live-size apply failure restores the original size and removes a new recovery point");
    CheckOriginalWithSize(registry, cursorKey, 144);

    Check(controller.Apply(Theme::BlackCat, 96), "apply the theme after a live-size retry");
    registry.failNextApplySize = true;
    Check(!controller.SetPointerBaseSize(256) &&
        controller.LastError() == Error::RefreshFailed &&
        registry.appliedSizes == std::vector<unsigned>({96, 144, 96, 256, 96}) &&
        controller.PointerBaseSize() == 96 &&
        controller.ActiveTheme() == Theme::BlackCat && controller.CanRestoreOriginal(),
        "a live resize failure restores the active theme size and retains its original recovery point");

    registry.failNextApplySize = true;
    Check(!controller.RestoreOriginal() &&
        controller.LastError() == Error::RestoreFailed &&
        registry.appliedSizes == std::vector<unsigned>({96, 144, 96, 256, 96, 144, 96}) &&
        controller.PointerBaseSize() == 96 && registry.appliedTheme == Theme::BlackCat &&
        controller.ActiveTheme() == Theme::BlackCat && controller.CanRestoreOriginal(),
        "a failed original-size reset rolls back the active theme and preserves recovery");
    WriteDefinitionAssets(source, static_cast<std::size_t>(Theme::CurvyChrome));
    registry.failNextApplySize = true;
    Check(!controller.Apply(Theme::CurvyChrome) && controller.LastError() == Error::RefreshFailed &&
        controller.ActiveTheme() == Theme::BlackCat && registry.appliedTheme == Theme::BlackCat,
        "failed theme switch restores the previous theme's visual sizing scope");
    Check(controller.RestoreOriginal() && registry.appliedSizes.back() == 144 &&
        !controller.CanRestoreOriginal(), "retrying reset restores the original live size");
    CheckOriginalWithSize(registry, cursorKey, 144);
}

void CheckOriginalWindowsSizeRecovery(const fs::path& root) {
    const auto source = root / L"original-windows-size-source";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    for (const unsigned originalSize : {1u, 24u, 48u, 64u}) {
        const auto suffix = std::to_wstring(originalSize);
        const std::wstring cursorKey = L"Test\\OriginalWindowsSize" + suffix + L"\\Cursors";
        const std::wstring restoreKey = L"Test\\OriginalWindowsSize" + suffix + L"\\Original";
        const auto original = DwordValue(originalSize);
        FakeCursorRegistry registry;
        Seed(registry, cursorKey);
        registry.Write(cursorKey, L"CursorBaseSize", original);
        MouseAppearanceController controller(registry, source, root / (L"original-windows-size-user-" + suffix),
            cursorKey, restoreKey);
        Check(controller.PointerBaseSize() == 64 &&
            controller.ReapplySavedSize() &&
            registry.appliedSizes.empty(),
            "show the Lume default while startup leaves the external scheme untouched");

        registry.failNextApplySize = true;
        Check(!controller.Apply(Theme::BlackCat, 96) &&
            controller.LastError() == Error::RefreshFailed &&
            registry.appliedSizes == std::vector<unsigned>({96, originalSize}) &&
            !controller.CanRestoreOriginal(),
            "failed theme application restores the original Windows live size");
        CheckOriginalWithSize(registry, cursorKey, originalSize);

        registry.failNextApplySize = true;
        Check(!controller.SetPointerBaseSize(144) &&
            controller.LastError() == Error::RefreshFailed &&
            registry.appliedSizes == std::vector<unsigned>({96, originalSize, 144, originalSize}) &&
            !controller.CanRestoreOriginal(),
            "failed size-only application restores the original Windows live size");
        CheckOriginalWithSize(registry, cursorKey, originalSize);

        Check(controller.Apply(Theme::BlackCat, 96) && controller.RestoreOriginal() &&
            registry.appliedSizes.back() == originalSize && !controller.CanRestoreOriginal(),
            "reset restores the exact original Windows size");
        CheckOriginalWithSize(registry, cursorKey, originalSize);
        const auto& restored = registry.values.at({cursorKey, L"CursorBaseSize"});
        Check(restored.type == original.type && restored.bytes == original.bytes,
            "recovery preserves the original Windows size type and bytes");
    }
}

void CheckContinuousPointerSizes(const fs::path& root) {
    const auto source = root / L"continuous-size-source";
    const auto user = root / L"continuous-size-user";
    const std::wstring cursorKey = L"Test\\ContinuousSize\\Cursors";
    const std::wstring restoreKey = L"Test\\ContinuousSize\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
    Check(controller.Apply(Theme::BlackCat, 32), "apply cat at the minimum continuous size");
    const auto arrow = registry.values.at({cursorKey, L"Arrow"});
    for (unsigned size = 32; size <= 256; ++size)
        Check(controller.SetPointerBaseSize(size) && controller.PointerBaseSize() == size &&
            registry.appliedSizes.back() == size &&
            registry.values.at({cursorKey, L"Arrow"}).bytes == arrow.bytes &&
            controller.ActiveTheme() == Theme::BlackCat,
            "every integer size is saved and passed unchanged to the live cursor application");
    Check(controller.RestoreOriginal(), "restore after every continuous cat size");
    CheckOriginal(registry, cursorKey);
}

void CheckContinuousThemeGroupsAndRecovery(const fs::path& root) {
    struct ThemeCase {
        Theme theme;
        const wchar_t* directory;
        const std::array<const wchar_t*, 17>* files;
    };
    const std::array<ThemeCase, 1> themes{{
        {Theme::BlackBowTooth, L"black-bow", &Files}
    }};
    struct SizeCase { unsigned size; const wchar_t* group; };
    const std::array<SizeCase, 11> sizes{{
        {32, L"32-48-64"}, {37, L"32-48-64"}, {48, L"32-48-64"}, {64, L"32-48-64"},
        {65, L"72-96-128"}, {80, L"72-96-128"}, {120, L"72-96-128"}, {128, L"72-96-128"},
        {129, L"256"}, {200, L"256"}, {256, L"256"}
    }};
    const auto source = root / L"continuous-theme-source";
    WriteBowAssets(source);
    for (std::size_t themeIndex = 0; themeIndex < themes.size(); ++themeIndex) {
        const auto& theme = themes[themeIndex];
        const auto suffix = std::to_wstring(themeIndex);
        const auto user = root / (L"continuous-theme-user-" + suffix);
        const std::wstring cursorKey = L"Test\\ContinuousTheme" + suffix + L"\\Cursors";
        const std::wstring restoreKey = L"Test\\ContinuousTheme" + suffix + L"\\Original";
        FakeCursorRegistry registry;
        Seed(registry, cursorKey);
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(80));
        {
            MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
            Check(controller.SetPointerBaseSize(80) && controller.Apply(theme.theme) && controller.PointerBaseSize() == 80 &&
                registry.appliedSizes.back() == 80,
                "theme selection preserves an existing intermediate pointer size");
            for (const auto& size : sizes) {
                Check(controller.SetPointerBaseSize(size.size) &&
                    controller.PointerBaseSize() == size.size &&
                    registry.appliedSizes.back() == size.size &&
                    controller.ActiveTheme() == theme.theme && controller.ThemeAvailable(theme.theme),
                    "continuous sizing preserves the active full theme and its availability");
                for (std::size_t roleIndex = 0; roleIndex < Roles.size(); ++roleIndex) {
                    const auto filename = std::wstring((*theme.files)[roleIndex]) + L"_" + size.group + L".ani";
                    const auto installed = user / theme.directory / size.group / filename;
                    Check(ReadStringValue(registry.values.at({cursorKey, Roles[roleIndex]})) ==
                            installed.wstring() && fs::is_regular_file(installed),
                        "all 17 roles use the smallest source group covering the requested size");
                }
                Check(controller.PreviewCursorPath(theme.theme, size.size) ==
                        source / theme.directory / size.group /
                            (std::wstring((*theme.files)[0]) + L"_" + size.group + L".ani"),
                    "continuous preview lookup resolves the corresponding source group");
            }
            Check(controller.SetPointerBaseSize(120), "choose an intermediate size before restarting");
        }
        {
            MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
            Check(restarted.PointerBaseSize() == 120 && restarted.ActiveTheme() == theme.theme &&
                restarted.ReapplySavedSize() && registry.appliedSizes.back() == 120,
                "restart recognizes and reapplies an intermediate size without snapping");
            const auto beforeArrow = registry.values.at({cursorKey, L"Arrow"});
            registry.failNextApplySize = true;
            Check(!restarted.SetPointerBaseSize(200) &&
                restarted.LastError() == Error::RefreshFailed &&
                restarted.PointerBaseSize() == 120 && registry.appliedSizes.back() == 120 &&
                registry.values.at({cursorKey, L"Arrow"}).bytes == beforeArrow.bytes &&
                restarted.ActiveTheme() == theme.theme && restarted.CanRestoreOriginal(),
                "failed resizing across source groups restores the exact previous size and all mappings");
            Check(restarted.RestoreOriginal() && registry.appliedSizes.back() == 80,
                "reset restores the original intermediate Windows size");
            CheckOriginalWithSize(registry, cursorKey, 80);
        }
    }
}

void CheckSavedSizeReapplication(const fs::path& root) {
    const auto source = root / L"saved-size-source";
    const auto user = root / L"saved-size-user";
    const std::wstring cursorKey = L"Test\\SavedSize\\Cursors";
    const std::wstring restoreKey = L"Test\\SavedSize\\Original";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    {
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
        Check(controller.ReapplySavedSize() && registry.appliedSizes.empty(),
            "startup leaves a scheme without an explicit size untouched");
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(144));
        Check(controller.ReapplySavedSize() && registry.appliedSizes.empty(),
            "startup leaves an external explicit size without Lume ownership untouched");
        Check(controller.SetPointerBaseSize(80) && !controller.ActiveTheme() &&
            controller.CanRestoreOriginal() && !registry.appliedTheme &&
            registry.appliedSizes == std::vector<unsigned>{80},
            "a size-only change applies immediately and records Lume recovery ownership");
    }
    {
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
        const auto refreshes = registry.refreshCount;
        Check(restarted.ReapplySavedSize() &&
            registry.appliedSizes == std::vector<unsigned>({80, 80}) &&
            !restarted.ActiveTheme() && !registry.appliedTheme && registry.refreshCount == refreshes,
            "startup reapplies a size-only choice from the saved Lume recovery point");
        registry.failNextApplySize = true;
        Check(!restarted.ReapplySavedSize() && restarted.PointerBaseSize() == 80 &&
            restarted.CanRestoreOriginal() && registry.refreshCount == refreshes,
            "startup reports a live-size failure while preserving its saved size and recovery");
        Check(restarted.RestoreOriginal(), "restore the original scheme after a size-only restart");
        CheckOriginalWithSize(registry, cursorKey, 144);

        const auto count = registry.appliedSizes.size();
        Check(restarted.ReapplySavedSize() && registry.appliedSizes.size() == count,
            "startup stops owning a size after its recovery point is cleared");
        WriteFile(user / L"black-cat" / L"black-cat.cur", "previous installation");
        registry.Write(cursorKey, L"Arrow",
            StringValue((user / L"black-cat" / L"black-cat.cur").wstring()));
        Check(restarted.ActiveTheme() == Theme::BlackCat &&
            !restarted.CanRestoreOriginal() && restarted.ReapplySavedSize() &&
            registry.appliedSizes.size() == count + 1 && registry.appliedSizes.back() == 144,
            "startup reapplies a recognized installed theme even without a recovery point");
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(24));
        Check(restarted.ReapplySavedSize() && registry.appliedSizes.size() == count + 1,
            "startup skips a size below the supported range");
        registry.Remove(cursorKey, L"CursorBaseSize");
        Check(restarted.ReapplySavedSize() && registry.appliedSizes.size() == count + 1,
            "startup skips a recognized theme with no explicit size");
    }
}

void CheckAllThemeMappingsAndRecovery(const fs::path& root) {
    constexpr std::array<const wchar_t*, 18> SelectedIds{
        L"black-cat", L"black-bow", L"bold-cartoon-pixel", L"animated-drawn",
        L"lightning-1",
        L"the-green-and-blue-trailing-neon",
        L"the-green-glowing-nuclear",
        L"curvy-chrome",
        L"bubbles",
        L"water-5",
        L"green-gee-indeed",
        L"purple-glowing",
        L"hand-drawn-4",
        L"glowing-rgb",
        L"obsidian-8jan2016",
        L"lightning-plasma",
        L"internal-combustion-animated",
        L"hacker"
    };
    Check(ThemeCount == SelectedIds.size(), "only the selected theme definitions are present");
    const auto source = root / L"all-themes-source";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    for (std::size_t index = 0; index < ThemeCount; ++index) {
        const auto& pack = detail::CursorPacks[index];
        Check(std::wstring_view(pack.directory) == SelectedIds[index] &&
            pack.schemeName && *pack.schemeName, "theme definitions match the selected order and ids");
        for (std::size_t roleIndex = 0; roleIndex < Roles.size(); ++roleIndex) {
            Check(std::wstring_view(pack.roles[roleIndex].role) == Roles[roleIndex] &&
                pack.roles[roleIndex].file, "each definition declares all 17 standard roles in order");
            const auto relative = ResolveTestCursorFile(pack.roles[roleIndex].file, 64);
            if (!relative.empty()) {
                Check(relative.is_relative() && relative.lexically_normal() == relative,
                    "theme cursor files have normalized relative paths");
                for (const auto& component : relative)
                    Check(component != L"..", "theme cursor paths stay below the theme directory");
                Check(relative.extension() == L".cur" || relative.extension() == L".ani",
                    "role files preserve the source CUR or ANI extension");
            }
        }
        if (index) WriteDefinitionAssets(source, index);
    }
    for (std::size_t index = 1; index < ThemeCount; ++index) {
        const auto theme = static_cast<Theme>(index);
        const auto& pack = detail::CursorPacks[index];
        const auto suffix = std::to_wstring(index);
        const auto user = root / (L"all-themes-user-" + suffix);
        const auto cursorKey = L"Test\\AllThemes" + suffix + L"\\Cursors";
        const auto restoreKey = L"Test\\AllThemes" + suffix + L"\\Original";
        FakeCursorRegistry registry;
        Seed(registry, cursorKey);
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(48));
        const auto checkRoles = [&](unsigned size) {
            Check(registry.appliedTheme == theme,
                "apply, resize and rollback normalize only the currently active theme");
            for (std::size_t roleIndex = 0; roleIndex < Roles.size(); ++roleIndex) {
                const auto relative = ResolveTestCursorFile(pack.roles[roleIndex].file, size);
                const auto expected = relative.empty() ? std::wstring{} :
                    (user / pack.directory / relative).wstring();
                Check(ReadStringValue(registry.values.at({cursorKey, Roles[roleIndex]})) == expected,
                    "theme roles use their declared files and missing roles explicitly use Windows defaults");
                if (!relative.empty()) Check(fs::is_regular_file(expected), "every mapped role was copied");
            }
        };
        {
            MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
            Check(controller.Apply(Theme::BlackBowTooth, 96), "seed a previous full theme");
            Check(controller.Apply(theme, 37) && controller.ActiveTheme() == theme &&
                controller.PointerBaseSize() == 37 && registry.appliedSizes.back() == 37 &&
                controller.ThemeAvailable(theme),
                "each selected theme replaces a previous full theme at an arbitrary size");
            checkRoles(37);
            Check(controller.PreviewCursorPath(theme, 37) ==
                source / pack.directory / ResolveTestCursorFile(pack.roles.front().file, 37),
                "each selected theme resolves a preview from its actual Arrow file");
            Check(controller.SetPointerBaseSize(200) && controller.PointerBaseSize() == 200 &&
                registry.appliedSizes.back() == 200 && controller.ActiveTheme() == theme,
                "each selected theme resizes without changing its identity");
            checkRoles(200);
            registry.failNextApplySize = true;
            Check(!controller.SetPointerBaseSize(80) && controller.PointerBaseSize() == 200 &&
                controller.ActiveTheme() == theme && registry.appliedSizes.back() == 200 &&
                controller.LastError() == Error::RefreshFailed && controller.CanRestoreOriginal(),
                "each selected theme rolls a failed resize back to its exact prior size");
            checkRoles(200);
        }
        {
            MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
            Check(restarted.ActiveTheme() == theme && restarted.PointerBaseSize() == 200 &&
                restarted.ReapplySavedSize() && registry.appliedSizes.back() == 200 &&
                registry.appliedTheme == theme,
                "restart identifies every selected theme and reapplies its exact saved size");
            Check(restarted.RestoreOriginal() && registry.appliedSizes.back() == 48 &&
                !registry.appliedTheme && !restarted.CanRestoreOriginal(),
                "reset restores the original scheme without normalizing the user's files");
            CheckOriginalWithSize(registry, cursorKey, 48);
        }
        const auto last = std::find_if(pack.roles.rbegin(), pack.roles.rend(),
            [](const auto& role) { return *role.file != L'\0'; });
        Check(last != pack.roles.rend(), "each theme supplies a cursor source");
        const auto invalidFile = source / pack.directory / ResolveTestCursorFile(last->file, 64);
        Check(fs::remove(invalidFile), "remove one isolated fixture file");
        {
            FakeCursorRegistry missingRegistry;
            Seed(missingRegistry, cursorKey);
            MouseAppearanceController incomplete(missingRegistry, source,
                root / (L"incomplete-theme-user-" + suffix), cursorKey, restoreKey);
            Check(!incomplete.Apply(theme, 64) &&
                incomplete.LastError() == Error::CursorFilesUnavailable &&
                !incomplete.CanRestoreOriginal() && missingRegistry.refreshCount == 0,
                "an incomplete mixed CUR and ANI source is rejected before changing any role");
            CheckOriginal(missingRegistry, cursorKey);
        }
        WriteFile(invalidFile, "cursor fixture");
    }
}

void WriteRemoteCatalog(const fs::path& source) {
    auto themes = nlohmann::json::array();
    constexpr char HexDigits[] = "0123456789abcdef";
    for (std::size_t index = 0; index < detail::CursorPacks.size(); ++index) {
        const auto id = fs::path(detail::CursorPacks[index].directory).string();
        const auto fingerprint = std::string(62, '0') + HexDigits[(index >> 4) & 15] + HexDigits[index & 15];
        themes.push_back({{"id", id}, {"url", std::string("https://static.lumedesktop.com/lume/cursors/") + id + ".zip"},
            {"sha256", fingerprint}, {"size", 100}, {"unpackedBytes", 300}});
    }
    WriteFile(source.parent_path() / L"cursor-previews" / L"catalog.json",
        nlohmann::json{{"schemaVersion", 1}, {"themes", themes}}.dump());
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
}

template<class Condition> void Await(Condition condition, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!condition()) {
        Check(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void PumpUntilIdle(MouseAppearanceController& controller) {
    Await([&] {
        controller.PumpDownload();
        return !controller.DownloadingTheme();
    }, "asynchronous theme operation completed");
}

struct DownloadFixture {
    std::atomic<unsigned> calls{0}, transfers{0}, cancellations{0};
    std::atomic<bool> release{true}, failNext{false}, returnAfterCancellation{false};

    fs::path operator()(const lume::platform::windows::cursor::Pack& pack, const fs::path& root,
        const lume::platform::windows::cursor::Cancelled& cancelled,
        const lume::platform::windows::cursor::Progress& progress) {
        ++calls;
        const auto content = root / pack.sha256;
        if (progress) progress(25, 100);
        while (!release.load() && !(cancelled && cancelled()))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (cancelled && cancelled()) {
            ++cancellations;
            if (!returnAfterCancellation.load()) throw std::runtime_error("cursor-cancelled");
        }
        if (failNext.exchange(false)) throw std::runtime_error("cursor-network");
        if (!fs::exists(content)) {
            ++transfers;
            if (pack.id == "black-cat") WriteFile(content / L"black-cat" / L"black-cat.cur", "cat");
            else if (pack.id == "black-bow") WriteBowAssets(content);
            else {
                bool matched = false;
                for (std::size_t index = 1; index < detail::CursorPacks.size(); ++index)
                    if (fs::path(detail::CursorPacks[index].directory) == fs::path(pack.id)) {
                        WriteDefinitionAssets(content, index);
                        matched = true;
                        break;
                    }
                if (!matched) throw std::runtime_error("unexpected cursor theme");
            }
        }
        if (progress) progress(100, 100);
        return content;
    }
};

void CheckMidnight(const fs::path& root) {
    struct Companion final : MidnightHost {
        unsigned size = 0;
        unsigned starts = 0;
        bool fail = false;
        std::atomic<bool> cached{true};
        bool Available() const override { return cached.load(); }
        std::optional<lume::platform::windows::cursor::Pack> DownloadPack() const override {
            return lume::platform::windows::cursor::Pack{"helper", "https://example.invalid", "", 1, 1};
        }
        MidnightOptions current;
        DeskOptions settings;
        bool positionReset = false;
        bool ConfigureDesk(const DeskOptions& next, bool reset) override {
            if (fail || !Running()) return false;
            settings = next;
            size = next.size;
            positionReset = reset;
            return true;
        }
        bool Configure(const MidnightOptions& next) override {
            if (fail) return false;
            current = next;
            return true;
        }
        fs::path PreviewPath() const override { return L"midnight.png"; }
        bool Start(unsigned next, std::function<void()>) override {
            if (fail) return false;
            ++starts;
            size = next;
            return true;
        }
        bool Running() const override { return size != 0; }
        bool Resize(unsigned next) override { return Start(next, {}); }
        void Stop() override { size = 0; }
    } cat, desk;
    const auto source = root / L"midnight-source" / L"cursors";
    const auto user = root / L"midnight-user";
    const std::wstring preferences = L"Software\\LumeRemake\\MouseAppearance\\Midnight";
    {
        FakeCursorRegistry prefs;
        prefs.Write(preferences, L"enabled", DwordValue(7));
        prefs.Write(preferences, L"size", DwordValue(111));
        MouseAppearanceController controller(prefs, source, user, L"cursor", L"original");
        controller.AttachMidnight(cat, &desk);
        Check(!cat.Running() && !desk.Running() && !controller.ActiveTheme() &&
            !controller.SelectTheme(Theme::Midnight) && !controller.ToggleCompanion(Theme::DeskPet) &&
            !controller.DownloadingTheme() && !cat.starts && !desk.starts,
            "cached companions and legacy startup flags cannot bypass account verification");
        controller.SetMemberAccess(true);
        controller.SetMemberAccess(true);
        Check(cat.size == 111 && desk.Running() && cat.starts == 1 && desk.starts == 1 &&
            controller.ActiveTheme() == Theme::Midnight, "verification resumes saved companions exactly once");
        controller.SetMemberAccess(false);
        controller.PumpDownload();
        Check(!cat.Running() && !desk.Running() && !controller.ActiveTheme() &&
            !controller.SetMidnightSize(90) && !controller.SetDeskOptions({}) &&
            ReadDwordValue(prefs.values.at({preferences, L"enabled"})) == 7 && prefs.refreshCount == 0,
            "expiry suspends both helpers, preserves preferences and rejects stale controls");
        controller.SetMemberAccess(true);
        Check(cat.size == 111 && desk.Running(), "renewal restores suspended helpers and settings");
    }
    {
        FakeCursorRegistry prefs;
        prefs.Write(preferences, L"enabled", DwordValue(3));
        cat.cached = desk.cached = false;
        std::atomic<unsigned> requests{0};
        MouseAppearanceController controller(prefs, source, user, L"cursor", L"original",
            [&](const auto&, const fs::path& cache, const auto& cancelled, const auto&) {
                ++requests;
                while (!cancelled()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                cat.cached = true;
                return cache; // Simulate a successful transfer racing with sign-out.
            });
        controller.AttachMidnight(cat, &desk);
        Check(!controller.SelectTheme(Theme::DeskPet) && !controller.ToggleCompanion(Theme::Midnight) &&
            !controller.DownloadingTheme() && !controller.QueuedCompanion(), "no guest runtime transfers");
        controller.SetMemberAccess(true);
        Await([&] { return requests.load() == 1; }, "member restarts missing helper transfer");
        controller.SetMemberAccess(false);
        controller.PumpDownload();
        Check(requests == 1 && !controller.DownloadingTheme() && !controller.QueuedCompanion() &&
            !cat.Running() && !desk.Running(), "sign-out blocks late completion and queued companion");
    }
    {
        FakeCursorRegistry prefs;
        std::atomic<bool> release{false};
        std::atomic<unsigned> order{0};
        MouseAppearanceController controller(prefs, source, user, L"cursor", L"original",
            [&](const auto&, const fs::path& root, const auto& cancelled, const auto&) {
                while (!release.load() && !cancelled()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (cancelled()) return fs::path{};
                const auto n = ++order;
                if (n == 1) cat.cached = true;
                if (n == 2) desk.cached = true;
                return root;
            });
        cat.cached = desk.cached = false;
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        Check(controller.SelectTheme(Theme::Midnight) && controller.SelectTheme(Theme::DeskPet) &&
            controller.DownloadingTheme() == Theme::Midnight && controller.QueuedCompanion() == Theme::DeskPet,
            "both cold selections are retained when clicked in quick succession");
        release = true;
        PumpUntilIdle(controller);
        Check(cat.Running() && desk.Running() && controller.ActiveTheme() == Theme::DeskPet &&
            order == 2, "one cold download starts after the other and both run");
        Check(controller.ToggleCompanion(Theme::DeskPet) && !desk.Running() &&
            controller.ActiveTheme() == Theme::Midnight, "single off preserves other host");
        desk.cached = false;
        release = false;
        Check(controller.SelectTheme(Theme::DeskPet) && controller.SelectTheme(Theme::Midnight) &&
            controller.DownloadingTheme() == Theme::DeskPet, "focusing live host preserves other transfer");
        desk.cached = true;
        release = true;
        PumpUntilIdle(controller);
        Check(cat.Running() && desk.Running() && controller.ActiveTheme() == Theme::Midnight,
            "late completion keeps explicitly selected settings group");
        controller.Shutdown();
        MouseAppearanceController reopened(prefs, source, user, L"cursor", L"original");
        reopened.SetMemberAccess(true);
        reopened.AttachMidnight(cat, &desk);
        Check(cat.Running() && desk.Running() && reopened.ActiveTheme() == Theme::Midnight,
            "two live hosts and focused follower restored");
        cat.Stop();
        reopened.PumpDownload();
        Check(reopened.LastError() == Error::ApplyFailed && reopened.ActiveTheme() == Theme::DeskPet &&
            desk.Running() && ReadDwordValue(prefs.values.at({preferences,L"enabled"})) == 2,
            "a crashed host never dismisses its partner");
        Check(reopened.SelectTheme(Theme::Midnight) && reopened.RestoreOriginal() &&
            !cat.Running() && !desk.Running() && !reopened.ActiveTheme(), "upper reset stops both hosts");
    }
    for (unsigned skin = 0; skin < 12; ++skin) {
        FakeCursorRegistry legacy;
        MidnightOptions follower{64, 17, 4, skin, false, false, true, true, false};
        DeskOptions buddy{208, skin, 58, 1, 2, false, false, true, false, false};
        legacy.Write(preferences, L"options", DwordValue(follower.Encode()));
        legacy.Write(preferences, L"deskOptions", DwordValue(buddy.Encode()));
        MouseAppearanceController controller(legacy, source, user, L"cursor", L"original");
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        if (skin >= 6) follower.skin = buddy.skin = 0;
        buddy.mode = 0;
        buddy.opacity = 100;
        buddy.corner = 0;
        Check(controller.Options().Encode() == follower.Encode() &&
            controller.DeskSettings().Encode() == buddy.Encode(),
            "legacy cats migrate without carrying over the retired desk controls");
    }
    for (unsigned oldMode : {0u, 1u, 2u}) {
        for (unsigned flags = 0; flags < 4; ++flags) {
            const auto stored = 240u | (100u << 13) | (oldMode << 20) | (flags << 28);
            const auto migrated = DeskOptions::Decode(stored);
            const bool enabled = oldMode == 0 && flags == 2;
            Check(migrated.naps && migrated.toy == 1 && migrated.showKeyNames == enabled &&
                (migrated.Encode() >> 28) == (enabled ? 2u : 1u),
                "only explicit keyboard labels with legacy hints enabled survive migration");
        }
    }
    {
        const DeskOptions original{352, 15, 100, 0, 0, false, true, false, true, false};
        for (unsigned opacity = 30; opacity <= 100; ++opacity) {
            auto previous = original;
            previous.opacity = opacity;
            const auto migrated = DeskOptions::Decode(previous.Encode());
            Check(migrated.naps && migrated.toy == 1 && migrated.opacity == 100 && !migrated.showKeyNames,
                "old opacity values never select a toy or re-enable hidden key names");
        }
        for (const bool naps : {false, true}) for (unsigned toy = 0; toy < CatToyCount; ++toy) {
            auto buddy = original;
            buddy.naps = naps;
            buddy.toy = toy;
            const auto restored = DeskOptions::Decode(buddy.Encode());
            const auto message = restored.Wire();
            Check(restored.toy == toy && restored.naps == naps && (message & 0x3fffffffu) == original.Encode() &&
                ((message >> 30) & 7u) == toy && ((message >> 33) & 1u) == naps && (message >> 34) == 1,
                "all desk toy and nap choices reach the helper without altering its legacy settings");
        }
    }
    for (unsigned oldMode : {1u, 2u}) {
        FakeCursorRegistry legacy;
        const DeskOptions old{316, 9, 42, oldMode, 3, true, true, false, false, true};
        const DeskOptions expected{316, 9, 100, 0, 0, false, true, false, false, false};
        legacy.Write(preferences, L"enabled", DwordValue(2));
        legacy.Write(preferences, L"deskOptions", DwordValue(old.Encode() | 0x80000000u));
        MouseAppearanceController controller(legacy, source, user, L"cursor", L"original");
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        Check(desk.Running() && !desk.positionReset && !cat.Running() &&
            controller.DeskSettings().Encode() == expected.Encode() && desk.settings.Encode() == expected.Encode(),
            "DJ and gamepad migrate with skin and position intact and keyboard labels off");
        auto edited = controller.DeskSettings();
        edited.size = 280;
        Check(controller.SetDeskOptions(edited) && !desk.positionReset &&
            ReadDwordValue(legacy.values.at({preferences, L"deskOptions"})) == (edited.Encode() | 0x80000000u),
            "first edit persists migrated settings without reanchoring");
    }
    {
        FakeCursorRegistry current;
        for (unsigned skin = 0; skin < CatSkinCount; ++skin) {
            {
                MouseAppearanceController controller(current, source, user, L"cursor", L"original");
                controller.SetMemberAccess(true);
                controller.AttachMidnight(cat, &desk);
                MidnightOptions follower;
                DeskOptions buddy;
                buddy.skin = follower.skin = skin;
                Check(controller.SelectTheme(Theme::Midnight) && controller.SetMidnightOptions(follower) &&
                    cat.current.skin == skin && controller.SelectTheme(Theme::DeskPet) &&
                    controller.SetDeskOptions(buddy) && desk.settings.skin == skin,
                    "both helpers accept each cat from the new catalog");
                Check(ReadDwordValue(current.values.at({preferences, L"options"})) ==
                    (follower.Encode() | 0x80000000u) &&
                    ReadDwordValue(current.values.at({preferences, L"deskOptions"})) ==
                    (buddy.Encode() | 0x80000000u), "registry alone carries the catalog flag");
            }
            MouseAppearanceController restored(current, source, user, L"cursor", L"original");
            restored.SetMemberAccess(true);
            restored.AttachMidnight(cat, &desk);
            Check(restored.Options().skin == skin && restored.DeskSettings().skin == skin &&
                desk.Running() && desk.settings.skin == skin, "new cat survives restart in either module");
        }
        MidnightOptions follower;
        DeskOptions buddy;
        follower.skin = buddy.skin = 16;
        Check(!follower.Valid() && !buddy.Valid(), "reject out-of-range skins before packing");
    }
    FakeCursorRegistry registry;
    Seed(registry, L"cursor");
    WriteRemoteCatalog(source);
    for (const bool expire : {false, true}) for (const bool deskFirst : {false, true}) {
        FakeCursorRegistry prefs;
        Seed(prefs, L"cursor");
        const auto coldUser = root / (deskFirst ? L"cold-desk-first" : L"cold-pointer-first");
        DownloadFixture pointers;
        desk.cached = false;
        std::atomic<bool> release{false};
        MouseAppearanceController controller(prefs, source, coldUser, L"cursor", L"original",
            [&](const auto& pack, const fs::path& cache, const auto& cancelled, const auto& progress) {
                while (!release.load() && !cancelled()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (cancelled()) return fs::path{};
                if (pack.id != "helper") return pointers(pack, cache, cancelled, progress);
                desk.cached = true;
                return cache;
            });
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        Check(controller.SelectTheme(deskFirst ? Theme::DeskPet : Theme::Lightning) &&
            controller.SelectTheme(deskFirst ? Theme::Lightning : Theme::DeskPet),
            "request a cold pointer and desk pet before either transfer completes");
        if (expire) {
            controller.SetMemberAccess(false);
            Check(!controller.SelectTheme(Theme::Midnight) && !controller.ToggleCompanion(Theme::DeskPet) &&
                controller.DownloadingTheme() == Theme::Lightning && !controller.QueuedCompanion(),
                "expiry preserves the active or queued ordinary pointer transfer");
        }
        release = true;
        PumpUntilIdle(controller);
        Check(controller.SystemTheme() == Theme::Lightning && controller.CompanionEnabled(Theme::DeskPet) == !expire &&
            !cat.Running() && controller.LastError() == Error::None,
            "an ordinary pointer applies independently of companion eligibility");
    }
    desk.cached = true;
    DownloadFixture download;
    {
        MouseAppearanceController controller(registry, source, user, L"cursor", L"original", std::ref(download));
        controller.SetMemberAccess(true);
        Check(!controller.SelectTheme(Theme::Midnight), "companion unavailable without trial host");
        controller.AttachMidnight(cat);
        cat.fail = true;
        Check(!controller.SelectTheme(Theme::Midnight) && !controller.CanRestoreOriginal(),
            "unavailable companion does not create a cursor restore point");
        cat.fail = false;

        download.release = false;
        Check(controller.SelectTheme(Theme::Lightning), "begin switch to online theme");
        Await([&] { return download.calls.load() == 1; }, "begin online download");
        Check(controller.SelectTheme(Theme::Midnight) && download.cancellations == 1 &&
            !controller.DownloadingTheme() && controller.ActiveTheme() == Theme::Midnight,
            "companion cancels pending download");
        Check(cat.current.hidePointer && cat.current.showDot && cat.current.hideTyping &&
            cat.current.naps && cat.current.sounds && cat.current.toy == 1,
            "new companion enables interaction defaults");
        auto custom = cat.current;
        custom.hidePointer = custom.hideTyping = custom.sounds = false;
        custom.toy = 0;
        Check(controller.SetMidnightOptions(custom), "turn optional companion effects off");
        Check(controller.SetMidnightSize(111) && !controller.SetMidnightSize(151) &&
            cat.size == 111 && registry.refreshCount == 0 && registry.appliedSizes.empty() &&
            !registry.values.count({L"cursor", L"CursorBaseSize"}), "companion size is isolated");
        download.release = true;
        download.failNext = true;
        Check(controller.SelectTheme(Theme::NeonTrail), "try another download");
        PumpUntilIdle(controller);
        Check(controller.LastError() == Error::DownloadFailed && cat.Running(),
            "failed download keeps companion");
    }
    Check(!cat.Running(), "controller shutdown closes companion");
    {
        MouseAppearanceController controller(registry, source, user, L"cursor", L"original", std::ref(download));
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat);
        Check(cat.size == 111 && controller.CanRestoreOriginal(), "restore companion on startup");
        Check(!cat.current.sounds && !cat.current.hideTyping && !cat.current.hidePointer && !cat.current.toy,
            "user overrides survive restart");
        Check(controller.ResetSettings(Theme::Midnight) && cat.current.sounds && cat.current.hidePointer &&
            cat.current.hideTyping && cat.current.showDot && cat.current.naps && cat.current.toy == 1,
            "module reset restores the interaction defaults");
        Check(controller.RestoreOriginal() && !cat.Running() && registry.refreshCount == 0,
            "reset companion without a Windows cursor restore point");
        Check(controller.SelectTheme(Theme::Midnight), "reselect companion");

        Check(controller.SelectTheme(Theme::Lightning), "select ordinary theme");
        PumpUntilIdle(controller);
        Check(!cat.Running() && controller.ActiveTheme() == Theme::Lightning,
            "only stop companion once cursor application succeeds");
        Check(controller.SelectTheme(Theme::Midnight) && controller.RestoreOriginal() &&
            !controller.ActiveTheme() && !cat.Running(), "reset companion and prior cursor changes");
        Check(controller.SelectTheme(Theme::Midnight), "restart after reset");
        cat.Stop();
        controller.PumpDownload();
        Check(controller.LastError() == Error::ApplyFailed && !controller.ActiveTheme(),
            "lost companion releases selection");
    }
    {
        MouseAppearanceController controller(registry, source, user, L"cursor", L"original");
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        Check(!cat.Running() && !desk.Running(), "unexpected exit does not persist broken startup");
        Check(controller.SelectTheme(Theme::Midnight), "restart follower");
        desk.fail = true;
        Check(!controller.SelectTheme(Theme::DeskPet) && cat.Running() && !desk.Running() &&
            controller.ActiveTheme() == Theme::Midnight, "failed replacement preserves running follower");
        desk.fail = false;
        Check(controller.SelectTheme(Theme::DeskPet) && desk.size == 240 && desk.settings.naps &&
            desk.settings.toy == 1 && cat.Running() &&
            !controller.ResetSettings(Theme::Midnight), "coexisting hosts reject stale panel resets");
        registry.failedKey = preferences;
        registry.failedName = L"enabled";
        registry.failNextWrite = true;
        Check(!controller.ToggleCompanion(Theme::Midnight) && cat.Running() && desk.Running() &&
            controller.ActiveTheme() == Theme::DeskPet, "failed disable leaves both hosts running");
        Check(controller.ToggleCompanion(Theme::Midnight) && !cat.Running() && desk.Running() &&
            controller.ToggleCompanion(Theme::Midnight) && cat.Running() && desk.Running() &&
            controller.SelectTheme(Theme::DeskPet), "toggle follower without stopping desk pet");
        const DeskOptions custom{480, 11, 30, 2, 3, true, true, false, true, true, 0, false};
        const DeskOptions expected{480, 11, 100, 0, 0, false, true, false, true, false, 0, false};
        Check((DeskOptions{}.Encode() >> 28) == 2u,
            "key labels default on without a separate hint setting");
        Check(controller.SetDeskOptions(custom) && !desk.positionReset && desk.settings.Encode() == expected.Encode() &&
            ReadDwordValue(registry.values.at({preferences, L"deskOptions"})) == (expected.Encode() | 0x80000000u),
            "stale settings edits cannot change the fixed controls or reset the dragged position");
        auto edit = expected;
        edit.toy = CatToyCount;
        Check(!controller.SetDeskOptions(edit), "reject invalid toys before updating either the registry or helper");
        edit.toy = 5;
        registry.failedName = L"deskOptions";
        registry.failNextWrite = true;
        Check(!controller.SetDeskOptions(edit) && controller.LastError() == Error::CursorRegistryUnavailable &&
            desk.settings.toy == 0 && !desk.settings.naps && cat.current.toy == 1 && cat.current.naps,
            "a failed save leaves the desk pet and pointer follower unchanged");
        desk.fail = true;
        Check(!controller.ResetSettings(Theme::DeskPet) &&
            controller.DeskSettings().Encode() == expected.Encode() &&
            ReadDwordValue(registry.values.at({preferences, L"deskOptions"})) == (expected.Encode() | 0x80000000u),
            "failed desk reset rolls back the normalized settings");
        desk.fail = false;
    }
    Check(!desk.Running(), "shutdown closes desk pet");
    {
        MouseAppearanceController controller(registry, source, user, L"cursor", L"original", std::ref(download));
        controller.SetMemberAccess(true);
        controller.AttachMidnight(cat, &desk);
        const auto& saved = desk.settings;
        Check(desk.Running() && cat.Running() && saved.size == 480 && saved.skin == 11 &&
            saved.opacity == 100 && saved.mode == 0 && saved.corner == 0 && !saved.locked &&
            saved.fade && !saved.hideFullscreen && saved.animateSwap && !desk.positionReset && !saved.showKeyNames &&
            !saved.naps && !saved.toy && cat.current.naps && cat.current.toy == 1,
            "restore independent desk settings and keep saved placement after failed reset");
        auto follower = cat.current;
        follower.toy = 4;
        follower.naps = false;
        Check(controller.SetMidnightOptions(follower) && !saved.toy && !saved.naps,
            "editing follower activities does not change the desk pet");
        Check(controller.ResetSettings(Theme::DeskPet) && desk.positionReset && desk.size == 240 &&
            !saved.locked && !saved.fade && saved.hideFullscreen && saved.animateSwap && saved.showKeyNames &&
            saved.mode == 0 && saved.skin == 0 && saved.naps && saved.toy == 1 &&
            !cat.current.naps && cat.current.toy == 4, "desk reset restores its own defaults only");
        auto actualKeys = saved;
        actualKeys.showKeyNames = false;
        Check(controller.SetDeskOptions(actualKeys) && !desk.settings.showKeyNames && (actualKeys.Encode() >> 28) == 1u &&
            !DeskOptions::Decode(actualKeys.Encode()).showKeyNames && !DeskOptions::Decode(14u << 24 | 100u << 13 | 240u).showKeyNames,
            "disabled key labels stay off in both current and previous layouts");
        Check(controller.SelectTheme(Theme::Midnight) && desk.Running() && cat.size == 80 &&
            cat.current.hidePointer, "return to follower with its own settings");
        const auto starts = desk.starts;
        Check(controller.SelectTheme(Theme::DeskPet) && controller.SelectTheme(Theme::Lightning),
            "replace only the follower with an ordinary pointer");
        PumpUntilIdle(controller);
        Check(controller.ActiveTheme() == Theme::Lightning && controller.SystemTheme() == Theme::Lightning &&
            !cat.Running() && controller.CompanionEnabled(Theme::DeskPet) && desk.starts == starts,
            "ordinary pointer takes settings focus and keeps the same desk pet running");
        Check(controller.SetPointerBaseSize(137) && registry.appliedTheme == Theme::Lightning && desk.size == 240 &&
            controller.SelectTheme(Theme::DeskPet) && controller.ActiveTheme() == Theme::DeskPet &&
            controller.SystemTheme() == Theme::Lightning && desk.starts == starts,
            "resize the pointer and refocus the desk pet without losing the selected pointer");
        registry.failNextApplySize = true;
        Check(!controller.Apply(Theme::BlackCat) && registry.appliedTheme == Theme::Lightning &&
            controller.SystemTheme() == Theme::Lightning && controller.ActiveTheme() == Theme::DeskPet &&
            desk.Running() && desk.starts == starts, "failed pointer apply preserves desk pet, focus and Windows theme");
        Check(controller.SelectTheme(Theme::NeonTrail), "switch ordinary pointers with desk pet active");
        PumpUntilIdle(controller);
        Check(controller.SystemTheme() == Theme::NeonTrail && controller.ActiveTheme() == Theme::NeonTrail &&
            controller.CompanionEnabled(Theme::DeskPet) && desk.starts == starts && !cat.Running(),
            "a second ordinary pointer keeps the same live desk pet");
    }
    {
        MouseAppearanceController reopened(registry, source, user, L"cursor", L"original");
        Check(reopened.ReapplySavedSize(), "restore the Windows pointer before attaching hosts at startup");
        reopened.SetMemberAccess(true);
        reopened.AttachMidnight(cat, &desk);
        Check(reopened.SystemTheme() == Theme::NeonTrail && registry.appliedTheme == Theme::NeonTrail &&
            registry.appliedSizes.back() == 137 && reopened.CompanionEnabled(Theme::DeskPet) && !cat.Running(),
            "restart restores the selected pointer, its size and only the desk pet");
        const auto refreshes = registry.refreshCount;
        Check(reopened.ToggleCompanion(Theme::DeskPet) && !desk.Running() &&
            reopened.ActiveTheme() == Theme::NeonTrail && reopened.SystemTheme() == Theme::NeonTrail &&
            registry.refreshCount == refreshes && reopened.PointerBaseSize() == 137,
            "turning off the desk pet alone leaves Windows pointer roles and size untouched");
        Check(reopened.SelectTheme(Theme::DeskPet) && reopened.SelectTheme(Theme::Midnight),
            "activate both companions over the saved Windows pointer");
        registry.failedKey = preferences;
        registry.failedName = L"enabled";
        registry.failNextWrite = true;
        Check(!reopened.Apply(Theme::Lightning) && reopened.SystemTheme() == Theme::NeonTrail &&
            reopened.ActiveTheme() == Theme::Midnight && cat.Running() && desk.Running(),
            "failed follower disable rolls back the pointer and leaves both companions running");
        Check(reopened.RestoreOriginal() && !cat.Running() && !desk.Running() && !reopened.ActiveTheme(),
            "global reset restores the original Windows scheme and stops both companions");
        CheckOriginal(registry, L"cursor");
    }
}

void CheckRemoteThemeAsyncAndOffline(const fs::path& root) {
    const auto source = root / L"online-source" / L"cursors";
    const auto user = root / L"online-user" / L"Cursors";
    const std::wstring cursorKey = L"Test\\Online\\Cursors", restoreKey = L"Test\\Online\\Original";
    WriteRemoteCatalog(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    DownloadFixture download;
    download.release.store(false);
    std::atomic<unsigned> notifications{0};
    const auto callerThread = std::this_thread::get_id();
    registry.rejectWrite = [&](const auto&, const auto&, const auto&) {
        Check(std::this_thread::get_id() == callerThread, "worker must not write cursor registry");
        return false;
    };
    {
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey, std::ref(download));

        controller.SetChangedCallback([&] { ++notifications; });
        Check(controller.ThemeAvailable(Theme::BlackCat) && !controller.ThemeAvailable(Theme::BoldCartoonPixel),
            "fresh installation has bundled cat and downloadable remote themes");
        Check(controller.SelectTheme(Theme::BoldCartoonPixel), "select an uncached theme asynchronously");
        Await([&] { return download.calls.load() == 1; }, "background download started");
        Check(controller.DownloadingTheme() == Theme::BoldCartoonPixel && registry.refreshCount == 0 &&
            !controller.CanRestoreOriginal() && !controller.ActiveTheme(),
            "pending download does not modify the registry or create a restore point");
        CheckOriginal(registry, cursorKey);
        download.release.store(true);
        PumpUntilIdle(controller);
        Check(controller.ActiveTheme() == Theme::BoldCartoonPixel &&
            controller.ThemeAvailable(Theme::BoldCartoonPixel) &&
            controller.LastError() == Error::None && notifications.load() > 0 && download.transfers.load() == 1,
            "completed download is applied only when the UI pumps it");
        Check(controller.SetPointerBaseSize(200) && controller.PointerBaseSize() == 200 &&
            controller.ActiveTheme() == Theme::BoldCartoonPixel && download.transfers.load() == 1,
            "downloaded theme supports an intermediate size without network");
        Check(controller.SelectTheme(Theme::BlackCat) && controller.ActiveTheme() == Theme::BlackCat,
            "switch from downloaded theme to bundled cat");
        Check(controller.SelectTheme(Theme::BoldCartoonPixel), "select cached remote theme");
        PumpUntilIdle(controller);
        Check(controller.ActiveTheme() == Theme::BoldCartoonPixel && download.transfers.load() == 1,
            "cache verification reuses the theme offline");
    }
    const auto transfers = download.transfers.load();
    {
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey, std::ref(download));

        Check(restarted.ActiveTheme() == Theme::BoldCartoonPixel &&
            restarted.ThemeAvailable(Theme::BoldCartoonPixel) && restarted.PointerBaseSize() == 200 &&
            restarted.ReapplySavedSize() && registry.appliedSizes.back() == 200,
            "restart recognizes downloaded theme paths and reapplies their saved intermediate size");
        Check(restarted.SelectTheme(Theme::BoldCartoonPixel), "reselect downloaded theme after restart");
        PumpUntilIdle(restarted);
        Check(restarted.ActiveTheme() == Theme::BoldCartoonPixel && download.transfers.load() == transfers,
            "restarted controller reuses its offline cache");
        Check(restarted.RestoreOriginal(), "reset the downloaded theme");
        CheckOriginal(registry, cursorKey);
    }
}

void CheckAllRemoteThemesAndOfflineReuse(const fs::path& root) {
    const auto source = root / L"all-remote-source" / L"cursors";
    const auto user = root / L"all-remote-user";
    const std::wstring cursorKey = L"Test\\AllRemote\\Cursors";
    const std::wstring restoreKey = L"Test\\AllRemote\\Original";
    WriteRemoteCatalog(source);
    Check(fs::remove(source / L"black-cat" / L"black-cat.cur"),
        "download-only installation contains no bundled CUR or ANI");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(32));
    DownloadFixture download;
    {
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey, std::ref(download));

        Check(controller.PointerBaseSize() == 64 && !controller.ThemeAvailable(Theme::BlackCat) &&
            controller.ReapplySavedSize() && registry.appliedSizes.empty() && registry.refreshCount == 0,
            "a fresh download-only installation defaults to 64 without changing any Windows cursor");
        for (std::size_t offset = 0; offset < ThemeCount; ++offset) {
            const auto index = (offset + 2) % ThemeCount;
            const auto theme = static_cast<Theme>(index);
            Check(!controller.ThemeAvailable(theme) && controller.SelectTheme(theme),
                "each selected remote theme starts its first download");
            PumpUntilIdle(controller);
            Check(controller.ActiveTheme() == theme && controller.ThemeAvailable(theme) &&
                controller.PointerBaseSize() == 64 && registry.appliedSizes.back() == 64,
                "each selected remote theme is verified and applied at the first-use default 64");
            registry.Write(cursorKey, L"CursorBaseSize", DwordValue(32));
            Check(controller.PointerBaseSize() == 64,
                "a Windows size change cannot reset the active theme's readout");
            MouseAppearanceController reopened(registry, source, user, cursorKey, restoreKey, std::ref(download));
            Check(reopened.ActiveTheme() == theme && reopened.ReapplySavedSize() &&
                reopened.PointerBaseSize() == 64 && registry.appliedSizes.back() == 64 &&
                ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 64,
                "every active theme reopens and reapplies at 64 when Windows reports 32");
            const auto& pack = detail::CursorPacks[index];
            for (std::size_t roleIndex = 0; roleIndex < Roles.size(); ++roleIndex) {
                const auto relative = ResolveTestCursorFile(pack.roles[roleIndex].file, 64);
                const auto expected = theme == Theme::BlackCat && roleIndex != 0
                    ? std::wstring(L"C:\\Windows\\Cursors\\") + Roles[roleIndex] + L".cur"
                    : relative.empty() ? std::wstring{} : (user / pack.directory / relative).wstring();
                Check(ReadStringValue(registry.values.at({cursorKey, Roles[roleIndex]})) == expected,
                    "downloaded mixed role files are copied and missing roles cannot retain the previous theme");
            }
        }
        Check(download.transfers.load() == ThemeCount && download.calls.load() == ThemeCount,
            "all downloadable themes have distinct catalog entries and first-use transfers");
    }
    {
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey, std::ref(download));

        for (std::size_t offset = 0; offset < ThemeCount; ++offset) {
            const auto index = (offset + 2) % ThemeCount;
            const auto theme = static_cast<Theme>(index);
            Check(restarted.ThemeAvailable(theme) && restarted.SelectTheme(theme),
                "restart recognizes every selected theme in its downloaded cache");
            PumpUntilIdle(restarted);
            Check(restarted.ActiveTheme() == theme && restarted.SetPointerBaseSize(120) &&
                restarted.PointerBaseSize() == 120 && registry.appliedSizes.back() == 120 &&
                restarted.SetPointerBaseSize(64),
                "all cached themes can be selected and resized without another transfer");
        }
        Check(download.transfers.load() == ThemeCount,
            "restarting and selecting all themes reuses the existing offline files");
        Check(restarted.RestoreOriginal(), "restore the original scheme after all remote themes");
        CheckOriginalWithSize(registry, cursorKey, 32);
    }
}

void CheckSizePreferenceUpgrade(const fs::path& root) {
    const auto source = root / L"size-upgrade-source";
    const auto user = root / L"size-upgrade-user";
    const std::wstring cursorKey = L"Test\\SizeUpgrade\\Cursors", restoreKey = L"Test\\SizeUpgrade\\Original";
    WriteDefinitionAssets(source, static_cast<std::size_t>(Theme::Lightning));
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(32));
    {
        MouseAppearanceController old(registry, source, user, cursorKey, restoreKey);
        Check(old.Apply(Theme::Lightning, 32), "seed active Lightning with old 32 px state");
        registry.Remove(restoreKey, L"preferredSize");
    }
    {
        MouseAppearanceController upgraded(registry, source, user, cursorKey, restoreKey);
        Check(upgraded.ActiveTheme() == Theme::Lightning && upgraded.PointerBaseSize() == 64 &&
            upgraded.ReapplySavedSize() && registry.appliedSizes.back() == 64 &&
            ReadDwordValue(registry.values.at({cursorKey, L"CursorBaseSize"})) == 64,
            "upgrade the old 32 px default with Lightning already selected");
        registry.failedKey = restoreKey;
        registry.failedName = L"preferredSize";
        registry.failNextWrite = true;
        Check(!upgraded.SetPointerBaseSize(115) && upgraded.PointerBaseSize() == 64 &&
            registry.appliedSizes.back() == 64 && upgraded.ActiveTheme() == Theme::Lightning,
            "failure saving a new Lume size rolls back the active cursor and its readout");
        Check(upgraded.SetPointerBaseSize(32), "explicitly select 32 after upgrading");
    }
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(64));
    {
        MouseAppearanceController restarted(registry, source, user, cursorKey, restoreKey);
        Check(restarted.ReapplySavedSize() && restarted.PointerBaseSize() == 32 &&
            registry.appliedSizes.back() == 32 && restarted.SelectTheme(Theme::BlackCat) &&
            restarted.PointerBaseSize() == 32 && registry.appliedSizes.back() == 32,
            "a deliberate 32 px choice survives a system size change, restart and theme switch");
        Check(restarted.RestoreOriginal() && restarted.PointerBaseSize() == 64,
            "reset clears the Lume size preference and restores the original Windows size");
        CheckOriginalWithSize(registry, cursorKey, 32);
        Check(restarted.Apply(Theme::Lightning) && registry.appliedSizes.back() == 64,
            "Lightning uses the default after reset even on Windows 32 px");
    }
}

void CheckRemoteThemeFailureAndRetry(const fs::path& root) {
    const auto source = root / L"retry-source" / L"cursors";
    const std::wstring cursorKey = L"Test\\DownloadRetry\\Cursors", restoreKey = L"Test\\DownloadRetry\\Original";
    WriteRemoteCatalog(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    DownloadFixture download;
    download.failNext.store(true);
    MouseAppearanceController controller(registry, source, root / L"retry-user", cursorKey, restoreKey,
        std::ref(download));

    Check(controller.SelectTheme(Theme::BlackBowTooth), "begin failed download");
    PumpUntilIdle(controller);
    Check(controller.LastError() == Error::DownloadFailed && !controller.ThemeAvailable(Theme::BlackBowTooth) &&
        !controller.CanRestoreOriginal() && registry.refreshCount == 0, "failed download preserves original cursors");
    CheckOriginal(registry, cursorKey);
    Check(controller.SelectTheme(Theme::BlackBowTooth), "retry failed download");
    PumpUntilIdle(controller);
    Check(controller.LastError() == Error::None && controller.ActiveTheme() == Theme::BlackBowTooth &&
        download.calls.load() == 2 && download.transfers.load() == 1, "download retry applies successfully");
}

void CheckRemoteThemeCancellation(const fs::path& root) {
    const auto source = root / L"cancel-source" / L"cursors";
    const std::wstring cursorKey = L"Test\\DownloadCancel\\Cursors", restoreKey = L"Test\\DownloadCancel\\Original";
    WriteRemoteCatalog(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    DownloadFixture download;
    download.release.store(false);
    download.returnAfterCancellation.store(true);
    {
        MouseAppearanceController controller(registry, source, root / L"cancel-user", cursorKey, restoreKey,
            std::ref(download));

        Check(controller.SelectTheme(Theme::BoldCartoonPixel), "begin theme for cancellation");
        Await([&] { return download.calls.load() == 1; }, "cancellable worker started");
        Check(controller.RestoreOriginal() && !controller.DownloadingTheme(),
            "reset cancels a download before a restore point exists");
        controller.PumpDownload();
        Check(!controller.ActiveTheme() && registry.refreshCount == 0 &&
            !controller.CanRestoreOriginal() && download.cancellations.load() == 1,
            "late successful worker completion cannot apply after reset");
        CheckOriginal(registry, cursorKey);
        Check(controller.SelectTheme(Theme::AnimatedDrawn), "begin another uncached download");
        Await([&] { return download.calls.load() == 2; }, "second cancellable worker started");
        Check(controller.SelectTheme(Theme::BlackCat), "select bundled cat while another theme downloads");
        controller.PumpDownload();
        Check(controller.ActiveTheme() == Theme::BlackCat && !controller.DownloadingTheme() &&
            download.cancellations.load() == 2,
            "new theme selection cancels and supersedes an earlier worker result");
        Check(controller.RestoreOriginal(), "restore before shutdown cancellation");
        Check(controller.SelectTheme(Theme::BlackBowTooth), "begin download for explicit shutdown");
        Await([&] { return download.calls.load() == 3; }, "shutdown worker started");
        controller.Shutdown();
        controller.PumpDownload();
        Check(!controller.DownloadingTheme() && !controller.ActiveTheme() &&
            download.cancellations.load() == 3, "shutdown joins its cancelled worker without applying");
    }
    {
        MouseAppearanceController controller(registry, source, root / L"destructor-user", cursorKey, restoreKey,
            std::ref(download));

        Check(controller.SelectTheme(Theme::BoldCartoonPixel), "begin download before destruction");
        Await([&] { return download.calls.load() == 4; }, "destructor worker started");
    }
    Check(download.cancellations.load() == 4 && registry.refreshCount == 2,
        "destructor cancels and joins before its registry reference is released");
    CheckOriginal(registry, cursorKey);
}

void CheckSizeSelectionDuringDownload(const fs::path& root) {
    const auto source = root / L"download-size-source" / L"cursors";
    const std::wstring cursorKey = L"Test\\DownloadSize\\Cursors", restoreKey = L"Test\\DownloadSize\\Original";
    WriteRemoteCatalog(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    DownloadFixture download;
    download.release.store(false);
    MouseAppearanceController controller(registry, source, root / L"download-size-user", cursorKey, restoreKey,
        std::ref(download));

    Check(controller.Apply(Theme::BlackCat), "apply bundled theme before pending size selection");
    Check(controller.SelectTheme(Theme::BlackBowTooth), "download another theme before choosing size");
    Await([&] { return download.calls.load() == 1; }, "size selection download started");
    Check(controller.SetPointerBaseSize(37) && controller.SetPointerBaseSize(120) &&
        controller.SetPointerBaseSize(200),
        "accept multiple intermediate pointer sizes while a theme downloads");
    download.release.store(true);
    PumpUntilIdle(controller);
    Check(controller.ActiveTheme() == Theme::BlackBowTooth && controller.PointerBaseSize() == 200 &&
        registry.appliedSizes.back() == 200,
        "completed theme uses the last accepted pointer size");
    download.release.store(false);
    Check(controller.SelectTheme(Theme::AnimatedDrawn), "begin theme before a rejected size change");
    Await([&] { return download.calls.load() == 2; }, "rejected size download started");
    registry.failedKey = cursorKey;
    registry.failedName = L"CursorBaseSize";
    registry.failNextWrite = true;
    Check(!controller.SetPointerBaseSize(80) && controller.PointerBaseSize() == 200,
        "failed pending size change preserves the current pointer size");
    download.release.store(true);
    PumpUntilIdle(controller);
    Check(controller.ActiveTheme() == Theme::AnimatedDrawn && controller.PointerBaseSize() == 200 &&
        registry.appliedSizes.back() == 200,
        "completed theme preserves the last size whose save succeeded");
}

void CheckLegacyThemeSizeDuringDownload(const fs::path& root) {
    const auto source = root / L"legacy-download-source" / L"cursors";
    const auto user = root / L"legacy-download-user";
    const std::wstring cursorKey = L"Test\\LegacyDownload\\Cursors", restoreKey = L"Test\\LegacyDownload\\Original";
    WriteRemoteCatalog(source);
    FakeCursorRegistry registry;
    Seed(registry, cursorKey);
    registry.Write(cursorKey, L"CursorBaseSize", DwordValue(96));
    for (std::size_t index = 0; index < Roles.size(); ++index) {
        const auto file = user / L"black-bow" / L"72-96-128" /
            (std::wstring(Files[index]) + L"_72-96-128.ani");
        WriteFile(file, "previous installation");
        registry.Write(cursorKey, Roles[index], StringValue(file.wstring()));
    }
    DownloadFixture download;
    download.release.store(false);
    MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey, std::ref(download));
    Check(controller.ActiveTheme() == Theme::BlackBowTooth, "identify older install with one copied size");
    Check(controller.SelectTheme(Theme::BoldCartoonPixel), "download new theme from older install");
    Await([&] { return download.calls.load() == 1; }, "older install download started");
    Check(controller.SetPointerBaseSize(200), "accept incoming intermediate size on older install");
    Check(controller.DownloadingTheme() == Theme::BoldCartoonPixel,
        "size change preserves the newly selected theme while its download is pending");
    download.release.store(true);
    PumpUntilIdle(controller);
    Check(controller.ActiveTheme() == Theme::BoldCartoonPixel && controller.PointerBaseSize() == 200,
        "incoming theme uses the selected size after upgrading from one installed size");
}

void CheckRetiredManagedThemeRecovery(const fs::path& root) {
    const auto source = root / L"retired-source";
    WriteFile(source / L"black-cat" / L"black-cat.cur", "cat");
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        const auto suffix = std::to_wstring(scenario);
        const auto user = root / (L"retired-user-" + suffix);
        const auto cursorKey = L"Test\\Retired" + suffix + L"\\Cursors";
        const auto restoreKey = L"Test\\Retired" + suffix + L"\\Original";
        FakeCursorRegistry registry;
        Seed(registry, cursorKey);
        registry.Write(cursorKey, L"CursorBaseSize", DwordValue(48));
        MouseAppearanceController controller(registry, source, user, cursorKey, restoreKey);
        Check(controller.Apply(Theme::BlackCat, 96), "seed original snapshot for managed scheme recovery");
        registry.Write(cursorKey, L"Arrow", StringValue((user / L"retired-pack" / L"arrow.cur").wstring()));
        if (scenario == 1)
            registry.Write(cursorKey, L"Help", StringValue((root / L"external-user-choice.cur").wstring()));
        if (scenario == 2)
            registry.Write(cursorKey, L"Arrow",
                StringValue((root / (user.filename().wstring() + L"-external") / L"arrow.cur").wstring()));
        if (scenario == 3) registry.RemoveTree(restoreKey);
        if (scenario == 4) registry.failNextRefresh = true;
        const auto before = registry.values;
        const auto unchanged = [&] {
            return registry.values.size() == before.size() &&
                std::equal(registry.values.begin(), registry.values.end(), before.begin(),
                    [](const auto& left, const auto& right) {
                        return left.first == right.first && left.second.type == right.second.type &&
                            left.second.bytes == right.second.bytes;
                    });
        };
        Check(!controller.ActiveTheme(), "retired scheme is absent from the active theme map");
        if (scenario == 0) {
            Check(controller.ReapplySavedSize() && !controller.CanRestoreOriginal() &&
                controller.PointerBaseSize() == 64 && registry.appliedSizes.back() == 48,
                "startup restores an untouched retired managed scheme to its original Windows profile");
            CheckOriginalWithSize(registry, cursorKey, 48);
        } else if (scenario == 4) {
            Check(!controller.ReapplySavedSize() && controller.LastError() == Error::RestoreFailed &&
                unchanged(),
                "failed retired-scheme restoration rolls back every original registry value");
        } else {
            Check(controller.ReapplySavedSize() && unchanged(),
                "startup preserves external edits, sibling paths and schemes without a valid recovery point");
        }
    }
}

} // namespace

int main() {
    const auto root = TempRoot();
    try {
        Check(fs::create_directories(root), "create isolated test root");
        CheckMidnight(root);
        CheckThemeApplyAndRestore(root);
        CheckFailureRollsBack(root);
        CheckRefreshFailureRollsBack(root);
        CheckRestorePointFailure(root);
        CheckIncompleteRollback(root);
        CheckPathAndMissingAssets(root);
        CheckRawRestore(root);
        CheckPointerSizeSettings(root);
        CheckDefaultSizeSelection(root);
        CheckExplicitSizePreservationAndBowRemap(root);
        CheckLegacyRestorePointMigration(root);
        CheckPointerSizeWriteAndRefreshFailure(root);
        CheckActualSizeApplicationAndRestore(root);
        CheckActualSizeFailureRollsBack(root);
        CheckOriginalWindowsSizeRecovery(root);
        CheckContinuousPointerSizes(root);
        CheckContinuousThemeGroupsAndRecovery(root);
        CheckSavedSizeReapplication(root);
        CheckSizePreferenceUpgrade(root);
        CheckAllThemeMappingsAndRecovery(root);
        CheckRemoteThemeAsyncAndOffline(root);
        CheckAllRemoteThemesAndOfflineReuse(root);
        CheckRemoteThemeFailureAndRetry(root);
        CheckRemoteThemeCancellation(root);
        CheckSizeSelectionDuringDownload(root);
        CheckLegacyThemeSizeDuringDownload(root);
        CheckRetiredManagedThemeRecovery(root);
        RemoveTestRoot(root);
        std::cout << "Mouse cursor themes apply, switch, restore, and roll back in isolation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
