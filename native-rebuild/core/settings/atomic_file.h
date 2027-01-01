#pragma once
#include <string>
#include <string_view>

namespace lume::settings {
// Durable replace through any store with Write/Rename/Remove (disk or test fake):
// write the sibling ".tmp" payload, rename it over the target, and drop the
// temp file if either step fails. The store keeps its own fault injection and
// flush semantics, so every caller shares one crash-safe sequence.
template<class Store>
inline bool AtomicReplace(Store& files, const std::string& path, std::string_view value) {
    if (path.empty()) return true;
    const std::string pending = path + ".tmp";
    if (!files.Write(pending, std::string(value))) return false;
    if (files.Rename(pending, path)) return true;
    files.Remove(pending);
    return false;
}
}  // namespace lume::settings
