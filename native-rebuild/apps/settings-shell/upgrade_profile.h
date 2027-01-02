#pragma once
#include <cstddef>
#include <filesystem>
#include <set>
#include <string>

namespace lume::remake {
struct UpgradeProfilePaths {
    std::filesystem::path legacySettingsRoot;
    std::filesystem::path settingsRoot;
    std::filesystem::path remakeAccountRoot;
    std::filesystem::path legacyAccountRoot;
    bool legacySettingsUnavailable = false;
    bool legacyAccountUnavailable = false;
    // The DPAPI location remains per-user, independent of movable preferences.
    std::filesystem::path identityRoot{};
};

struct UpgradeProfileResult {
    bool ok = false;
    std::string settingsError;
    std::string accountError;
    std::filesystem::path selectedAccountRoot;
    std::size_t importedFiles = 0;
    // A session starting with a missing file may save a fresh profile and
    // inadvertently block the next attempt to import this group.
    std::set<std::wstring> deferredSettings;
    bool CanRestore(const wchar_t* name) const {
        return (settingsError.empty() || !deferredSettings.empty()) && !deferredSettings.count(name);
    }
};

// Call after acquiring the single-instance mutex and before constructing sessions.
// Existing settings groups always win, including damaged files and backup-only
// groups. Imported files retain an on-disk copy and never modify the old profile.
// Account credentials stay in their original directory because DPAPI binds them
// to that path. The durable root choice also preserves an explicit later sign-out.
UpgradeProfileResult PrepareUpgradeProfile(const UpgradeProfilePaths&) noexcept;

// Apply only after legacy import and before constructing the desktop sessions.
// Completed files are independent: a failed file must not reset the others again.
bool ApplyDesktopDefaults120(const std::filesystem::path& settingsRoot, UpgradeProfileResult& profile) noexcept;

// Install the packaged factory profile into a brand-new profile. Existing
// profiles (including upgrades) are never touched. Returns true when the
// profile was populated, in which case desktop-defaults markers are written so
// the reset passes leave the factory choices intact.
bool InstallFactoryProfile(const std::filesystem::path& settingsRoot,
                            const std::filesystem::path& wallpaperRoot,
                            const std::filesystem::path& factoryRoot) noexcept;
}
