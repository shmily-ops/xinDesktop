#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace lume::platform::windows::cursor {

struct Pack {
    std::string id;
    std::string url;
    std::string sha256;
    std::uint64_t size = 0;
    std::uint64_t unpackedBytes = 0;
};

using Cancelled = std::function<bool()>;
using Progress = std::function<void(std::uint64_t, std::uint64_t)>;
using Sink = std::function<void(const void*, std::size_t)>;
using Transport = std::function<void(const Sink&, const Cancelled&)>;

bool Ready(const Pack& pack, const std::filesystem::path& cacheRoot) noexcept;

// Blocking worker operation. The returned directory contains <pack.id>/.
// Failures throw cursor-cancelled, cursor-network, cursor-integrity,
// cursor-archive or cursor-cache. Themes are public and reusable offline.
std::filesystem::path Ensure(const Pack& pack, const std::filesystem::path& cacheRoot,
    const Cancelled& cancelled = {}, const Progress& progress = {});

// Uses the production stream, integrity, extraction, and cache publication path.
std::filesystem::path EnsureForTests(const Pack& pack, const std::filesystem::path& cacheRoot,
    const Cancelled& cancelled, const Progress& progress, const Transport& transport,
    const Transport& fallbackTransport = {});

} // namespace lume::platform::windows::cursor
