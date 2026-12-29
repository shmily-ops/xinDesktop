#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace lume::remake {

// Resolve both stores once, before creating any settings writers or players.
class UserStorage {
public:
    // An original-shell picker returned the folder itself. Empty means automatic;
    // nullopt means we cannot determine the choice until the profile is online.
    using OriginalLocation = std::function<std::optional<std::filesystem::path>(bool wallpaper)>;
    bool Initialize(const std::filesystem::path& program, const std::filesystem::path& localRoot,
                    bool importPreview = true, const OriginalLocation& original = {}) noexcept;
    const std::filesystem::path& Directory(bool wallpaper) const { return stores_[wallpaper].active; }
    const std::filesystem::path& Pending(bool wallpaper) const { return stores_[wallpaper].pending; }
    bool MoveFailed(bool wallpaper) const { return stores_[wallpaper].failed; }
    // A running player or writer keeps the same directory until shutdown.
    bool SetDirectory(bool wallpaper, const std::filesystem::path& parent) noexcept;

private:
    struct Store {
        std::filesystem::path active, pending;
        bool custom = false, pendingDefault = false, failed = false;
    };
    std::filesystem::path program_, local_;
    std::wstring user_;
    std::array<Store, 2> stores_;
    std::filesystem::path Target(bool wallpaper, const std::filesystem::path& parent) const;
    std::filesystem::path Record(bool wallpaper) const;
    bool Save(bool wallpaper, const Store& store) const;
    bool Open(bool wallpaper, bool importPreview, const OriginalLocation& original);
};

} // namespace lume::remake
