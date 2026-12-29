#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace lume::remake {

// Read-only discovery of the original shell's settings and media.
struct LegacyWallpaperPaths {
    std::filesystem::path settings, program, localData;
    bool settingsUnavailable = false;
    // Windows and the frame index both retain absolute paths to the settings
    // shell's own sign-in stills. These do not move with the media library.
    std::filesystem::path frameRoot{};
    std::filesystem::path previousProgram{};

    // The selected root can be empty of media or temporarily offline. An empty
    // path means no explicit choice; nullopt means the settings were unreadable.
    static std::optional<std::filesystem::path> Preferred(const std::filesystem::path& settings) noexcept;

    // Called on the wallpaper actor. Empty means no previous library; nullopt
    // means the old location could not be checked and must be retried.
    std::optional<std::string> Find(const std::filesystem::path& current) const noexcept;
};

} // namespace lume::remake
