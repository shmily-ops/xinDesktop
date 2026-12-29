#include "platform/windows/cursor_theme_download.h"
#include "platform/windows/desk_pet_catalog.h"
#include "platform/windows/midnight_catalog.h"
#include "vendor/nlohmann/json.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace lume::platform::windows::cursor;

void Check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}
std::string Sha256(const std::string& bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "hash provider");
    Check(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0, "create hash");
    Check(BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
        static_cast<ULONG>(bytes.size()), 0) >= 0, "hash bytes");
    std::array<unsigned char, 32> digest{};
    Check(BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0, "finish hash");
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    std::string value;
    for (const auto byte : digest) {
        value += "0123456789abcdef"[byte >> 4];
        value += "0123456789abcdef"[byte & 15];
    }
    return value;
}
void U16(std::string& target, unsigned value) {
    target += static_cast<char>(value & 255);
    target += static_cast<char>((value >> 8) & 255);
}
void U32(std::string& target, std::uint32_t value) {
    U16(target, value & 65535);
    U16(target, value >> 16);
}
std::string Deflate(const std::string& bytes) {
    std::string value;
    std::size_t offset = 0;
    do {
        const auto count = std::min<std::size_t>(65535, bytes.size() - offset);
        value += offset + count == bytes.size() ? '\1' : '\0';
        U16(value, static_cast<unsigned>(count));
        U16(value, static_cast<unsigned>(count) ^ 65535u);
        value.append(bytes, offset, count);
        offset += count;
    } while (offset < bytes.size());
    return value;
}
struct ZipFile {
    std::string name, bytes;
    bool compressed = false;
};
std::string Zip(const std::vector<ZipFile>& files) {
    std::string zip, central;
    for (const auto& file : files) {
        const auto offset = static_cast<std::uint32_t>(zip.size());
        const auto compressed = file.compressed ? Deflate(file.bytes) : file.bytes;
        const auto method = file.compressed ? 8u : 0u;
        U32(zip, 0x04034b50);
        U16(zip, 20);
        U16(zip, 0);
        U16(zip, method);
        U32(zip, 0);
        U32(zip, 0);
        U32(zip, static_cast<std::uint32_t>(compressed.size()));
        U32(zip, static_cast<std::uint32_t>(file.bytes.size()));
        U16(zip, static_cast<unsigned>(file.name.size()));
        U16(zip, 0);
        zip += file.name;
        zip += compressed;
        U32(central, 0x02014b50);
        U16(central, 20);
        U16(central, 20);
        U16(central, 0);
        U16(central, method);
        U32(central, 0);
        U32(central, 0);
        U32(central, static_cast<std::uint32_t>(compressed.size()));
        U32(central, static_cast<std::uint32_t>(file.bytes.size()));
        U16(central, static_cast<unsigned>(file.name.size()));
        U16(central, 0);
        U16(central, 0);
        U16(central, 0);
        U16(central, 0);
        U32(central, 0);
        U32(central, offset);
        central += file.name;
    }
    const auto offset = static_cast<std::uint32_t>(zip.size());
    zip += central;
    U32(zip, 0x06054b50);
    U32(zip, 0);
    U16(zip, static_cast<unsigned>(files.size()));
    U16(zip, static_cast<unsigned>(files.size()));
    U32(zip, static_cast<std::uint32_t>(central.size()));
    U32(zip, offset);
    U16(zip, 0);
    return zip;
}
Pack Describe(const std::string& archive, const std::vector<ZipFile>& files) {
    Pack pack{"black-bow", "https://static.lumedesktop.com/lume/cursors/test.zip",
        Sha256(archive), archive.size(), 0};
    for (const auto& file : files) pack.unpackedBytes += file.bytes.size();
    return pack;
}
Transport Bytes(const std::string& archive, unsigned* calls = nullptr) {
    return [&archive, calls](const Sink& sink, const Cancelled&) {
        if (calls) ++*calls;
        for (std::size_t offset = 0; offset < archive.size();) {
            const auto count = std::min<std::size_t>(37, archive.size() - offset);
            sink(archive.data() + offset, count);
            offset += count;
        }
    };
}
template<class Action> void Fails(Action action, const char* expected) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Check(std::string(error.what()) == expected, "unexpected failure");
        return;
    }
    throw std::runtime_error("expected failure");
}
void Empty(const fs::path& root) {
    Check(!fs::exists(root) || fs::is_empty(root), "failed operation left partial files");
}
void Run(const fs::path& root) {
    const std::vector<ZipFile> files{
        {"black-bow/72-96-128/arrow.ani", std::string(100000, 'a'), true},
        {"black-bow/source-info/readme.txt", "source attribution", false},
        {"README.md", "cursor information", false},
        {"CC0-1.0.txt", "license", false}};
    const auto archive = Zip(files);
    const auto pack = Describe(archive, files);
    const auto cache = root / L"cache";
    Check(!Ready(pack, cache), "empty cache accepted");
    unsigned calls = 0;
    std::uint64_t received = 0;
    const auto progress = [&](std::uint64_t count, std::uint64_t total) {
        Check(count >= received && count <= total && total == pack.size, "invalid progress");
        received = count;
    };
    const auto installed = EnsureForTests(pack, cache, {}, progress, Bytes(archive, &calls));
    Check(calls == 1 && received == pack.size && Ready(pack, cache), "public cursor download without an account");
    Check(installed == cache / pack.sha256 && fs::file_size(installed / files.front().name) == 100000,
        "published content path");
    const auto offline = [](const Sink&, const Cancelled&) { throw std::runtime_error("offline"); };
    Check(EnsureForTests(pack, cache, {}, {}, offline) == installed, "offline cache reuse");
    {
        std::ofstream output(installed / files.front().name, std::ios::binary | std::ios::trunc);
        output << "broken";
    }
    Check(!Ready(pack, cache), "corrupt cursor cache accepted");
    EnsureForTests(pack, cache, {}, {}, Bytes(archive, &calls));
    Check(calls == 2 && Ready(pack, cache), "corrupt cache repair");
    const auto partial = root / L"partial";
    Fails([&] {
        EnsureForTests(pack, partial, {}, {}, [&](const Sink& sink, const Cancelled&) {
            sink(archive.data(), archive.size() - 1);
        });
    }, "cursor-integrity");
    Empty(partial);
    auto wrongHash = pack;
    wrongHash.sha256 = std::string(64, '0');
    Fails([&] { EnsureForTests(wrongHash, partial, {}, {}, Bytes(archive)); }, "cursor-integrity");
    Empty(partial);
    Fails([&] {
        EnsureForTests(pack, partial, {}, {}, [&](const Sink& sink, const Cancelled&) {
            sink(archive.data(), archive.size());
            sink("x", 1);
        });
    }, "cursor-integrity");
    Empty(partial);
    bool cancel = false;
    Fails([&] {
        EnsureForTests(pack, partial, [&] { return cancel; }, {},
            [&](const Sink& sink, const Cancelled&) {
                sink(archive.data(), 30);
                cancel = true;
                sink(archive.data() + 30, 30);
            });
    }, "cursor-cancelled");
    Empty(partial);
    Fails([&] { EnsureForTests(pack, partial, {}, {}, offline); }, "offline");
    Empty(partial);
    const std::vector<std::vector<ZipFile>> invalid{
        {{"black-bow/../escape.ani", "cursor", false}},
        {{"../escape.ani", "cursor", false}},
        {{"unrelated/arrow.ani", "cursor", false}},
        {{"black-bow/CON.ani", "cursor", false}},
        {{"black-bow/arrow.ani", "first", false}, {"black-bow/ARROW.ani", "second", false}},
        {{"black-bow/arrow.ani", "first", false}, {"black-bow/arrow.ani/child", "second", false}}};
    for (const auto& invalidFiles : invalid) {
        const auto invalidZip = Zip(invalidFiles);
        const auto invalidPack = Describe(invalidZip, invalidFiles);
        try { EnsureForTests(invalidPack, partial, {}, {}, Bytes(invalidZip)); }
        catch (const std::exception&) {}
        Check(!Ready(invalidPack, partial), "invalid archive published");
        Empty(partial);
    }
    auto wrongOrigin = pack;
    wrongOrigin.url = "https://static.lumedesktop.com.evil.invalid/theme.zip";
    Fails([&] { EnsureForTests(wrongOrigin, partial, {}, {}, Bytes(archive)); }, "cursor-integrity");
    Empty(partial);

    unsigned primaryCalls = 0, fallbackCalls = 0, progressResets = 0;
    const auto fallbackCache = root / L"fallback-cache";
    const auto fallback = [&](const Sink& sink, const Cancelled& cancelled) {
        ++fallbackCalls;
        unsigned temporaryDirectories = 0;
        for (const auto& entry : fs::directory_iterator(fallbackCache)) {
            Check(entry.is_directory() && entry.path().extension() == L".tmp",
                "fallback encountered an unexpected cache entry");
            ++temporaryDirectories;
        }
        Check(temporaryDirectories == 1, "primary partial directory survived into fallback");
        Bytes(archive)(sink, cancelled);
    };
    const auto fallbackInstalled = EnsureForTests(pack, fallbackCache, {},
        [&](std::uint64_t count, std::uint64_t) { if (count == 0) ++progressResets; },
        [&](const Sink& sink, const Cancelled&) {
            ++primaryCalls;
            sink(archive.data(), archive.size() / 2);
            throw std::runtime_error("cursor-network");
        }, fallback);
    Check(primaryCalls == 1 && fallbackCalls == 1 && progressResets == 2 &&
        Ready(pack, fallbackCache) && fallbackInstalled == fallbackCache / pack.sha256,
        "network fallback must restart a fresh verified archive");
    Check(std::distance(fs::directory_iterator(fallbackCache), fs::directory_iterator{}) == 1,
        "fallback left partial directories");
    EnsureForTests(pack, fallbackCache, {}, {}, offline, fallback);
    Check(fallbackCalls == 1, "verified cache reuse invoked fallback");

    for (const auto* failure : {"cursor-cancelled", "cursor-integrity", "cursor-archive",
            "cursor-cache", "offline"}) {
        Fails([&] {
            EnsureForTests(pack, partial, {}, {},
                [&](const Sink& sink, const Cancelled&) {
                    sink(archive.data(), 30);
                    throw std::runtime_error(failure);
                }, fallback);
        }, failure);
        Check(fallbackCalls == 1, "non-network failure invoked fallback");
        Empty(partial);
    }
    Fails([&] {
        EnsureForTests(wrongHash, partial, {}, {}, Bytes(archive), fallback);
    }, "cursor-integrity");
    Check(fallbackCalls == 1, "archive hash mismatch invoked fallback");
    Empty(partial);
    const std::vector<ZipFile> escapingFiles{{"black-bow/../escape.ani", "cursor", false}};
    const auto escapingArchive = Zip(escapingFiles);
    const auto escapingPack = Describe(escapingArchive, escapingFiles);
    Fails([&] {
        EnsureForTests(escapingPack, partial, {}, {}, Bytes(escapingArchive), fallback);
    }, "cursor-archive");
    Check(fallbackCalls == 1, "invalid ZIP entry invoked fallback");
    Empty(partial);
    cancel = false;
    Fails([&] {
        EnsureForTests(pack, partial, [&] { return cancel; }, {},
            [&](const Sink& sink, const Cancelled&) {
                sink(archive.data(), 30);
                cancel = true;
                throw std::runtime_error("cursor-network");
            }, fallback);
    }, "cursor-cancelled");
    Check(fallbackCalls == 1, "cancelled network failure invoked fallback");
    Empty(partial);
    cancel = false;
    Fails([&] {
        EnsureForTests(pack, partial, {}, {},
            [&](const Sink& sink, const Cancelled&) {
                sink(archive.data(), 30);
                throw std::runtime_error("cursor-network");
            }, [&](const Sink& sink, const Cancelled&) {
                ++fallbackCalls;
                sink(archive.data(), 50);
                throw std::runtime_error("cursor-network");
            });
    }, "cursor-network");
    Check(fallbackCalls == 2, "failed fallback retried more than once");
    Empty(partial);

    for (auto forged : {DeskPetRuntime, DeskPetPreview, MidnightRuntime, MidnightPreview}) {
        forged.sha256 = Sha256(archive);
        Fails([&] { Ensure(forged, partial, {}, {}); }, "cursor-integrity");
        Empty(partial);
    }
}

// Run the test executable from a staged payload next to the two pinned ZIPs.
// The fixtures are read-only; only the per-test cache is modified.
void LocalCompanion(const fs::path& root, bool damaged, bool midnight) {
    std::wstring module(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    Check(length && length < module.size(), "test module path");
    module.resize(length);
    const auto directory = fs::path(module).parent_path() / L"ui/assets/desk-pet-local";
    const auto& runtime = midnight ? MidnightRuntime : DeskPetRuntime;
    const auto& preview = midnight ? MidnightPreview : DeskPetPreview;
    const auto prefix = midnight ? "MIDNIGHT_LOCAL_" : "DESK_PET_LOCAL_";
    for (const auto& pack : {runtime, preview}) {
        const auto archive = directory / (pack.sha256 + ".zip");
        Check(fs::is_regular_file(archive) && fs::file_size(archive) == pack.size,
            "stage both full-size companion archives beside the test executable");
        std::ifstream input(archive, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(input)), {});
        Check(bytes.size() == pack.size && (Sha256(bytes) != pack.sha256) == damaged,
            "unexpected local companion fixture hash");
        const auto cache = root / pack.id;
        if (damaged) {
            Fails([&] { Ensure(pack, cache, {}, {}); }, "cursor-integrity");
            Empty(cache);
            std::cout << prefix << "REJECT_PASS " << pack.id << "\n";
            continue;
        }
        bool cancel = false;
        Fails([&] {
            Ensure(pack, cache, [&] { return cancel; },
                [&](std::uint64_t count, std::uint64_t) { cancel = count > 0; });
        }, "cursor-cancelled");
        Empty(cache);
        std::uint64_t received = 0;
        const auto installed = Ensure(pack, cache, {}, [&](std::uint64_t count, std::uint64_t total) {
            Check(count >= received && count <= total && total == pack.size, "local transport progress");
            received = count;
        });
        Check(received == pack.size && installed == cache / pack.sha256 && Ready(pack, cache),
            "local companion publication");
        Check(Ensure(pack, cache, {}, [](std::uint64_t, std::uint64_t) {
            throw std::runtime_error("verified companion cache unexpectedly reloaded");
        }) == installed, "verified local cache reuse");
        const auto content = installed / pack.id / (pack.id == runtime.id
            ? (midnight ? L"LumeMidnight.exe" : L"LumeDeskPet.exe")
            : (midnight ? L"midnight.png" : L"desk-pet.png"));
        std::ofstream(content, std::ios::binary | std::ios::trunc) << "broken";
        Check(!Ready(pack, cache), "damaged local cache accepted");
        Check(Ensure(pack, cache, {}, {}) == installed && Ready(pack, cache), "local companion cache repair");
        std::cout << prefix << "PASS " << pack.id << "\n";
    }
}

void PublishedPacks(const fs::path& catalogPath, const fs::path& archives,
    const fs::path& sources, const fs::path& root) {
    std::ifstream catalogStream(catalogPath, std::ios::binary);
    const auto catalog = nlohmann::json::parse(catalogStream);
    for (const auto& theme : catalog.at("themes")) {
        const Pack pack{theme.at("id").get<std::string>(), theme.at("url").get<std::string>(),
            theme.at("sha256").get<std::string>(), theme.at("size").get<std::uint64_t>(),
            theme.at("unpackedBytes").get<std::uint64_t>()};
        const auto name = pack.url.substr(pack.url.find_last_of('/') + 1);
        const auto transport = [&](const Sink& sink, const Cancelled&) {
            std::ifstream input(archives / name, std::ios::binary);
            Check(input.good(), "published archive missing");
            std::array<char, 65536> bytes{};
            while (input) {
                input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                const auto count = input.gcount();
                if (count > 0) sink(bytes.data(), static_cast<std::size_t>(count));
            }
            Check(input.eof(), "published archive read failure");
        };
        const auto installed = EnsureForTests(pack, root, {}, {}, transport);
        Check(Ready(pack, root), "published pack not ready");
        std::size_t count = 0;
        for (const auto& item : fs::recursive_directory_iterator(sources / pack.id)) {
            if (!item.is_regular_file()) continue;
            const auto relative = item.path().lexically_relative(sources);
            const auto target = installed / relative;
            std::ifstream original(item.path(), std::ios::binary), extracted(target, std::ios::binary);
            Check(original.good() && extracted.good(), "published cursor missing");
            const std::string originalBytes((std::istreambuf_iterator<char>(original)), {});
            const std::string extractedBytes((std::istreambuf_iterator<char>(extracted)), {});
            Check(Sha256(originalBytes) == Sha256(extractedBytes), "published cursor differs from source");
            ++count;
        }
        std::cout << "CURSOR_PUBLISHED_PASS " << pack.id << " files=" << count << "\n";
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const auto root = fs::temp_directory_path() /
        (L"lume-cursor-download-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    try {
        fs::create_directory(root);
        Run(root);
        if (argc == 2) {
            const std::wstring mode(argv[1]);
            if (mode == L"--desk-pet-local" || mode == L"--desk-pet-damaged")
                LocalCompanion(root, mode == L"--desk-pet-damaged", false);
            else if (mode == L"--midnight-local" || mode == L"--midnight-damaged")
                LocalCompanion(root, mode == L"--midnight-damaged", true);
        }
        if (argc == 4) PublishedPacks(argv[1], argv[2], argv[3], root / L"published");
        fs::remove_all(root);
        std::cout << "CURSOR_DOWNLOAD_PASS stream hash zip cache repair offline cancellation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "CURSOR_DOWNLOAD_FAIL " << error.what() << "\n";
        std::cerr << "evidence " << root << "\n";
        return 1;
    }
}
