#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace lume::platform::windows {

struct CursorSizeMapping {
    std::wstring role;
    // Empty selects the built-in Windows resource for this role.
    std::filesystem::path file;
    // Only Lume-provided artwork should be fitted to the standard visual size.
    bool normalize = false;
};

// Call after applying and refreshing the saved Windows cursor scheme. Loading
// explicit dimensions preserves ANI animation and scales each cursor hotspot.
// A false result requires the caller to refresh or restore its saved scheme.
bool ApplyCursorSize(const std::vector<CursorSizeMapping>& mappings, unsigned size) noexcept;

} // namespace lume::platform::windows
