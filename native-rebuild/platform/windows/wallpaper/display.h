#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace lume::platform::windows {

struct MpvDisplay {
    std::uint64_t id = 0;
    std::wstring name;
    RECT bounds{};
    bool primary = false;
    // Previous releases persisted a hash of the GDI name. Retain it only as migration metadata.
    std::uint64_t legacyId = 0;
    // False means id uses the persistent GDI source-name fallback rather than a physical device identity.
    bool stableIdentity = false;
};
struct MpvPlayerIdentity {
    DWORD pid = 0;
    std::uint64_t createdFileTime = 0;
};

std::vector<MpvDisplay> EnumerateMpvDisplays();

}  // namespace lume::platform::windows
