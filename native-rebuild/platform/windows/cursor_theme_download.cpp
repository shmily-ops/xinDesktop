#include "platform/windows/cursor_theme_download.h"
#include "platform/windows/desk_pet_catalog.h"
#include "platform/windows/midnight_catalog.h"
#include "platform/windows/text_util.h"
#include "vendor/nlohmann/json.hpp"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <vector>

#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_DEFLATE_APIS
#define MINIZ_NO_ZLIB_APIS
#define MINIZ_NO_MALLOC
#include "vendor/miniz/miniz_tinfl.h"

namespace lume::platform::windows::cursor {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
constexpr std::uint64_t MaxArchiveBytes = 512ULL * 1024 * 1024;
constexpr std::uint64_t MaxContentBytes = 1024ULL * 1024 * 1024;
constexpr std::size_t MaxEntries = 256;
constexpr auto InventoryName = L".cursor-inventory.json";

void Require(bool valid, const char* error = "cursor-archive") {
    if (!valid) throw std::runtime_error(error);
}
void Check(const Cancelled& cancelled) {
    Require(!cancelled || !cancelled(), "cursor-cancelled");
}
bool Hex(std::string_view value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

// The catalog and the cache inventory are separate trust boundaries. Each
// companion has a pinned archive and an exact list of pinned files inside it.
struct CompanionPackage {
    const Pack& pack;
    const wchar_t* filename;
    const char* contentHash;
    const char* noticeHash;
};
const CompanionPackage* CompanionFor(const std::string& id) {
    static const CompanionPackage packages[]{
        {MidnightRuntime, L"LumeMidnight.exe", MidnightExeHash, MidnightNoticeHash},
        {MidnightPreview, L"midnight.png", MidnightPreviewHash, nullptr},
        {DeskPetRuntime, L"LumeDeskPet.exe", DeskPetExeHash, DeskPetNoticeHash},
        {DeskPetPreview, L"desk-pet.png", DeskPetPreviewHash, nullptr}
    };
    for (const auto& package : packages)
        if (package.pack.id == id) return &package;
    return nullptr;
}
bool Valid(const Pack& pack) {
    if (const auto* companion = CompanionFor(pack.id)) {
        const auto& expected = companion->pack;
        return pack.sha256 == expected.sha256 && pack.url == expected.url &&
            pack.size == expected.size && pack.unpackedBytes == expected.unpackedBytes;
    }
    constexpr std::array<std::string_view, 18> supported{
        "lightning-1",
        "the-green-and-blue-trailing-neon",
        "the-green-glowing-nuclear",
        "curvy-chrome",
        "bubbles",
        "water-5",
        "green-gee-indeed",
        "purple-glowing",
        "hand-drawn-4",
        "glowing-rgb",
        "obsidian-8jan2016",
        "lightning-plasma",
        "internal-combustion-animated",
        "hacker",
        "bold-cartoon-pixel",
        "animated-drawn",
        "black-cat",
        "black-bow"
    };
    return std::find(supported.begin(), supported.end(), pack.id) != supported.end() && Hex(pack.sha256) &&
        pack.size >= 22 && pack.size <= MaxArchiveBytes &&
        pack.unpackedBytes > 0 && pack.unpackedBytes <= MaxContentBytes &&
        pack.url.rfind("https://static.lumedesktop.com/", 0) == 0 &&
        pack.url.size() < 2048 && pack.url.find_first_of("\\?#") == pack.url.npos &&
        std::none_of(pack.url.begin(), pack.url.end(), [](unsigned char c) { return c <= 32 || c >= 127; });
}
std::wstring Native(const fs::path& path) {
    auto value = path.wstring();
    std::replace(value.begin(), value.end(), L'/', L'\\');
    if (value.rfind(L"\\\\?\\", 0) == 0) return value;
    if (value.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + value.substr(2);
    return L"\\\\?\\" + value;
}
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}
    ~Handle() { Close(); }
    void Close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = INVALID_HANDLE_VALUE;
    }
};
struct Hash {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Hash() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0)
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    }
    ~Hash() {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    void Add(const void* bytes, std::size_t count) {
        Require(count <= MAXDWORD && hash && BCryptHashData(hash,
            static_cast<PUCHAR>(const_cast<void*>(bytes)), static_cast<ULONG>(count), 0) >= 0, "cursor-cache");
    }
    std::string Finish() {
        std::array<unsigned char, 32> digest{};
        Require(hash && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0,
            "cursor-cache");
        std::string value;
        for (const auto byte : digest) {
            value += "0123456789abcdef"[byte >> 4];
            value += "0123456789abcdef"[byte & 15];
        }
        return value;
    }
};
bool Directories(const fs::path& path, bool create) {
    if (!path.is_absolute() || path.root_name().wstring().size() != 2) return false;
    auto current = path.root_path();
    for (const auto& part : path.relative_path()) {
        if (part == L"." || part == L"..") return false;
        current /= part;
        auto attributes = GetFileAttributesW(Native(current).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES && create) {
            if (!CreateDirectoryW(Native(current).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            attributes = GetFileAttributesW(Native(current).c_str());
        }
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
std::uint64_t FileSize(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    Require(file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)), "cursor-cache");
    return (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}
HANDLE Open(const fs::path& path) {
    Require(Directories(path.parent_path(), false), "cursor-cache");
    return CreateFileW(Native(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}
std::string FileHash(const fs::path& path, std::uint64_t expected, const Cancelled& cancelled) {
    Handle file(Open(path));
    Require(FileSize(file.value) == expected, "cursor-integrity");
    Hash hash;
    std::array<char, 65536> buffer{};
    DWORD count = 0;
    for (;;) {
        Check(cancelled);
        Require(ReadFile(file.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr),
            "cursor-cache");
        if (!count) break;
        hash.Add(buffer.data(), count);
    }
    return hash.Finish();
}
fs::path Relative(const std::string& name, const Pack& pack) {
    Require(!name.empty() && name.size() <= 240 && name.front() != '/' && name.back() != '/' &&
        name.find_first_of("\\:") == name.npos &&
        std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }));
    const auto wide = text::Wide(name);
    Require(!wide.empty());
    const fs::path path(wide);
    Require(!path.is_absolute() && !path.has_root_path());
    for (const auto& component : path) {
        auto part = component.wstring();
        Require(!part.empty() && part != L"." && part != L".." && part.back() != L'.' && part.back() != L' ');
        std::transform(part.begin(), part.end(), part.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
        part = part.substr(0, part.find(L'.'));
        Require(part != L"CON" && part != L"PRN" && part != L"AUX" && part != L"NUL" &&
            !(part.size() == 4 && (part.substr(0, 3) == L"COM" || part.substr(0, 3) == L"LPT") &&
                part[3] >= L'1' && part[3] <= L'9'));
    }
    Require(*path.begin() == fs::path(pack.id) || name == "README.md" || name == "CC0-1.0.txt");
    return path;
}
std::wstring Key(const fs::path& path) {
    auto value = path.generic_wstring();
    std::transform(value.begin(), value.end(), value.begin(),
        [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return value;
}
bool Verified(const Pack& pack, const fs::path& directory, const Cancelled& cancelled = {}) {
    Handle file(Open(directory / InventoryName));
    const auto bytes = FileSize(file.value);
    Require(bytes > 0 && bytes <= 256 * 1024, "cursor-integrity");
    std::string encoded(static_cast<std::size_t>(bytes), '\0');
    DWORD count = 0;
    Require(ReadFile(file.value, encoded.data(), static_cast<DWORD>(bytes), &count, nullptr) && count == bytes,
        "cursor-cache");
    const auto inventory = Json::parse(encoded);
    Require(inventory.at("schemaVersion") == 1 && inventory.at("id") == pack.id &&
        inventory.at("sha256") == pack.sha256 && inventory.at("archiveBytes") == pack.size &&
        inventory.at("unpackedBytes") == pack.unpackedBytes && inventory.at("files").is_array() &&
        !inventory["files"].empty() && inventory["files"].size() <= MaxEntries, "cursor-integrity");
    std::set<std::wstring> names;
    std::uint64_t total = 0;
    bool hasCursor = false;
    const auto* companion = CompanionFor(pack.id);
    for (const auto& entry : inventory["files"]) {
        Check(cancelled);
        const auto relative = Relative(entry.at("path").get<std::string>(), pack);
        const auto size = entry.at("bytes").get<std::uint64_t>();
        const auto hash = entry.at("sha256").get<std::string>();
        Require(size <= pack.unpackedBytes - total && Hex(hash) && names.insert(Key(relative)).second &&
            FileHash(directory / relative, size, cancelled) == hash, "cursor-integrity");
        total += size;
        if (companion) {
            Require(relative.parent_path() == fs::path(pack.id), "cursor-integrity");
            if (relative.filename() == companion->filename) {
                Require(hash == companion->contentHash, "cursor-integrity");
                hasCursor = true;
            } else Require(companion->noticeHash && relative.filename() == L"ORIGIN.txt" &&
                hash == companion->noticeHash, "cursor-integrity");
        } else hasCursor = hasCursor || relative.extension() == L".ani" || relative.extension() == L".cur";
    }
    if (companion) {
        Require(names.size() == (companion->noticeHash ? 2u : 1u), "cursor-integrity");
        // The staging path includes both a full hash and a random suffix.
        // Enumerate it using the same long-path form as the file checks.
        for (const auto& item : fs::directory_iterator(Native(directory / pack.id))) {
            const auto name = item.path().filename();
            Require(name == companion->filename || (companion->noticeHash && name == L"ORIGIN.txt"),
                "cursor-integrity");
        }
    }
    Require(hasCursor && total == pack.unpackedBytes, "cursor-integrity");
    return true;
}
struct InternetHandle {
    HINTERNET value = nullptr;
    explicit InternetHandle(HINTERNET handle) : value(handle) {}
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};
class Request {
public:
    explicit Request(HINTERNET handle) : handle_(handle) {}
    ~Request() {
        if (!handle_) return;
        WinHttpCloseHandle(handle_);
        if (attached_) {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, [&] { return closed_; });
        }
    }
    void Attach() {
        auto context = reinterpret_cast<DWORD_PTR>(this);
        Require(handle_ && WinHttpSetOption(handle_, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)),
            "cursor-network");
        attached_ = WinHttpSetStatusCallback(handle_, Callback,
            WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        Require(attached_, "cursor-network");
    }
    void Begin() {
        std::lock_guard lock(mutex_);
        completed_ = bytes_ = error_ = 0;
    }
    void Await(BOOL started, DWORD event, const Cancelled& cancelled, Clock::time_point deadline) {
        const auto error = started ? ERROR_SUCCESS : GetLastError();
        Require(error == ERROR_SUCCESS || error == ERROR_IO_PENDING, "cursor-network");
        std::unique_lock lock(mutex_);
        for (;;) {
            Check(cancelled);
            Require(Clock::now() < deadline && !error_ && !closed_, "cursor-network");
            if (completed_ == event) return;
            condition_.wait_for(lock, std::chrono::milliseconds(20));
        }
    }
    DWORD Bytes() {
        std::lock_guard lock(mutex_);
        return bytes_;
    }
    HINTERNET Get() const { return handle_; }
    std::array<char, 65536> buffer{};
private:
    static void CALLBACK Callback(HINTERNET, DWORD_PTR context, DWORD status, void* info, DWORD length) {
        if (!context) return;
        auto& self = *reinterpret_cast<Request*>(context);
        std::lock_guard lock(self.mutex_);
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) self.closed_ = true;
        else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
            self.error_ = info && length == sizeof(WINHTTP_ASYNC_RESULT) ?
                static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError : ERROR_WINHTTP_INTERNAL_ERROR;
        } else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE ||
            status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE || status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) {
            self.completed_ = status;
            self.bytes_ = length;
        }
        self.condition_.notify_all();
    }
    HINTERNET handle_ = nullptr;
    bool attached_ = false, closed_ = false;
    DWORD completed_ = 0, bytes_ = 0, error_ = 0;
    std::mutex mutex_;
    std::condition_variable condition_;
};
// Prepare has already checked every catalog field and looked for a verified
// cache. An optional local ZIP replaces only the transport, never verification.
bool ReadLocalCompanion(const Pack& pack, const Sink& sink, const Cancelled& cancelled) {
    if (!CompanionFor(pack.id)) return false;
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) return false;
    executable.resize(length);
    const auto directory = fs::path(executable).parent_path();
    if (!directory.is_absolute()) return false;
    const auto archive = Native(directory / L"ui/assets/desk-pet-local" / (pack.sha256 + ".zip"));
    Handle file(CreateFileW(archive.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.value == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
        throw std::runtime_error("cursor-cache");
    }
    Require(FileSize(file.value) == pack.size, "cursor-integrity");
    std::array<char, 65536> buffer{};
    for (;;) {
        Check(cancelled);
        DWORD count = 0;
        Require(ReadFile(file.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr),
            "cursor-cache");
        if (!count) return true;
        sink(buffer.data(), count);
    }
}
void Download(const Pack& pack, const Sink& sink, const Cancelled& cancelled, bool fallback = false) {
    Check(cancelled);
    if (!fallback && ReadLocalCompanion(pack, sink, cancelled)) return;
    InternetHandle session(WinHttpOpen(L"LumeCursor/1.2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    Require(session.value && WinHttpSetTimeouts(session.value, 5000, 10000, 15000, 15000), "cursor-network");
    const auto* host = fallback ? L"lume-12345-1444884137.cos.ap-nanjing.myqcloud.com" :
        L"static.lumedesktop.com";
    InternetHandle connection(WinHttpConnect(session.value, host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    Require(connection.value != nullptr, "cursor-network");
    const auto path = text::Wide(pack.url.substr(std::string_view("https://static.lumedesktop.com").size()));
    Request request(WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    request.Attach();
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    Require(WinHttpSetOption(request.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) &&
        WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) &&
        WinHttpSetOption(request.Get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, sizeof(autologon)), "cursor-network");
    const auto deadline = Clock::now() + std::chrono::minutes(10);
    request.Begin();
    request.Await(WinHttpSendRequest(request.Get(), L"Accept-Encoding: identity\r\n", static_cast<DWORD>(-1),
        WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&request)),
        WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, cancelled, deadline);
    request.Begin();
    request.Await(WinHttpReceiveResponse(request.Get(), nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE,
        cancelled, deadline);
    DWORD status = 0, length = sizeof(status);
    Require(WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX) && status == 200, "cursor-network");
    for (;;) {
        request.Begin();
        request.Await(WinHttpReadData(request.Get(), request.buffer.data(), static_cast<DWORD>(request.buffer.size()), nullptr),
            WINHTTP_CALLBACK_STATUS_READ_COMPLETE, cancelled, deadline);
        const auto count = request.Bytes();
        if (!count) break;
        Require(count <= request.buffer.size(), "cursor-network");
        sink(request.buffer.data(), count);
    }
}
class Archive {
    Handle file_, mapping_;
public:
    const unsigned char* data = nullptr;
    std::uint64_t size = 0;
    explicit Archive(const fs::path& path) : file_(Open(path)) {
        size = FileSize(file_.value);
        Require(size >= 22 && size <= MaxArchiveBytes);
        mapping_.value = CreateFileMappingW(file_.value, nullptr, PAGE_READONLY, 0, 0, nullptr);
        Require(mapping_.value != nullptr, "cursor-cache");
        data = static_cast<const unsigned char*>(MapViewOfFile(mapping_.value, FILE_MAP_READ, 0, 0, 0));
        Require(data != nullptr, "cursor-cache");
    }
    ~Archive() { if (data) UnmapViewOfFile(data); }
    const unsigned char* At(std::uint64_t offset, std::uint64_t bytes) const {
        Require(offset <= size && bytes <= size - offset);
        return data + offset;
    }
    unsigned U16(std::uint64_t offset) const {
        const auto* value = At(offset, 2);
        return value[0] | (unsigned(value[1]) << 8);
    }
    std::uint32_t U32(std::uint64_t offset) const {
        return U16(offset) | (std::uint32_t(U16(offset + 2)) << 16);
    }
};
struct Entry {
    fs::path path;
    std::uint64_t bytes = 0, compressed = 0, offset = 0;
    unsigned method = 0;
    bool directory = false;
};
std::vector<Entry> Entries(const Archive& zip, const Pack& pack) {
    auto end = zip.size - 22;
    const auto first = zip.size > 65557 ? zip.size - 65557 : 0;
    while (zip.U32(end) != 0x06054b50 || end + 22 + zip.U16(end + 20) != zip.size) {
        Require(end > first);
        --end;
    }
    const auto count = zip.U16(end + 10);
    Require(zip.U16(end + 4) == 0 && zip.U16(end + 6) == 0 && zip.U16(end + 8) == count &&
        count > 0 && count <= MaxEntries);
    const auto central = zip.U32(end + 16);
    Require(std::uint64_t(central) + zip.U32(end + 12) == end);
    std::uint64_t at = central, unpacked = 0;
    std::set<std::wstring> names;
    std::vector<Entry> entries;
    for (unsigned index = 0; index < count; ++index) {
        Require(zip.U32(at) == 0x02014b50);
        zip.At(at, 46);
        const auto flags = zip.U16(at + 8), method = zip.U16(at + 10), nameSize = zip.U16(at + 28);
        const auto external = zip.U32(at + 38), mode = external >> 16;
        Require((flags & ~(8u | 0x800u | 6u)) == 0 && (method == 0 || method == 8) &&
            zip.U16(at + 34) == 0 && !(external & FILE_ATTRIBUTE_REPARSE_POINT) &&
            ((mode & 0170000u) == 0 || (mode & 0170000u) == 0100000u || (mode & 0170000u) == 0040000u));
        std::string name(reinterpret_cast<const char*>(zip.At(at + 46, nameSize)), nameSize);
        Require(!name.empty());
        const bool directory = name.back() == '/';
        if (directory) name.pop_back();
        const auto path = Relative(name, pack);
        Require(names.insert(Key(path)).second);
        const auto compressed = zip.U32(at + 20), bytes = zip.U32(at + 24), offset = zip.U32(at + 42);
        Require(compressed != MAXDWORD && bytes != MAXDWORD && offset != MAXDWORD &&
            bytes <= pack.unpackedBytes - unpacked && (!directory || (bytes == 0 && compressed == 0)) &&
            (method != 0 || compressed == bytes));
        unpacked += bytes;
        Require(zip.U32(offset) == 0x04034b50 && zip.U16(offset + 8) == method && zip.U16(offset + 6) == flags);
        const auto localNameSize = zip.U16(offset + 26), extra = zip.U16(offset + 28);
        const auto originalName = name + (directory ? "/" : "");
        Require(localNameSize == nameSize &&
            std::string(reinterpret_cast<const char*>(zip.At(offset + 30, nameSize)), nameSize) == originalName);
        const auto data = std::uint64_t(offset) + 30 + localNameSize + extra;
        Require(data <= central && compressed <= central - data);
        entries.push_back({path, bytes, compressed, data, method, directory});
        at += 46ULL + nameSize + zip.U16(at + 30) + zip.U16(at + 32);
        Require(at <= end);
    }
    Require(at == end && unpacked == pack.unpackedBytes);
    return entries;
}
std::string ExtractFile(const Archive& zip, const Entry& entry, const fs::path& destination,
    const Cancelled& cancelled) {
    Require(Directories(destination.parent_path(), true), "cursor-cache");
    Handle file(CreateFileW(Native(destination).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(file.value != INVALID_HANDLE_VALUE, "cursor-cache");
    Hash hash;
    std::uint64_t written = 0;
    const auto write = [&](const void* bytes, std::size_t count) {
        Check(cancelled);
        Require(count <= entry.bytes - written);
        DWORD saved = 0;
        Require(count <= MAXDWORD && (!count ||
            (WriteFile(file.value, bytes, static_cast<DWORD>(count), &saved, nullptr) && saved == count)), "cursor-cache");
        hash.Add(bytes, count);
        written += count;
    };
    const auto* compressed = zip.At(entry.offset, entry.compressed);
    if (entry.method == 0) {
        while (written < entry.bytes) {
            const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(65536, entry.bytes - written));
            write(compressed + written, count);
        }
    } else {
        tinfl_decompressor decoder{};
        tinfl_init(&decoder);
        std::array<mz_uint8, TINFL_LZ_DICT_SIZE> buffer{};
        std::size_t inputAt = 0, outputAt = 0;
        for (;;) {
            Check(cancelled);
            auto inputSize = static_cast<std::size_t>(entry.compressed) - inputAt;
            auto outputSize = buffer.size() - outputAt;
            const auto status = tinfl_decompress(&decoder, compressed + inputAt, &inputSize,
                buffer.data(), buffer.data() + outputAt, &outputSize, 0);
            inputAt += inputSize;
            write(buffer.data() + outputAt, outputSize);
            outputAt = (outputAt + outputSize) % buffer.size();
            if (status == TINFL_STATUS_DONE) {
                Require(inputAt == entry.compressed);
                break;
            }
            Require(status == TINFL_STATUS_HAS_MORE_OUTPUT && (inputSize || outputSize));
        }
    }
    Require(written == entry.bytes && FlushFileBuffers(file.value), "cursor-cache");
    return hash.Finish();
}
void Extract(const fs::path& archive, const fs::path& directory, const Pack& pack, const Cancelled& cancelled) {
    Archive zip(archive);
    const auto entries = Entries(zip, pack);
    auto inventory = Json{{"schemaVersion", 1}, {"id", pack.id}, {"sha256", pack.sha256},
        {"archiveBytes", pack.size}, {"unpackedBytes", pack.unpackedBytes}, {"files", Json::array()}};
    for (const auto& entry : entries) {
        Check(cancelled);
        if (entry.directory) {
            Require(Directories(directory / entry.path, true), "cursor-cache");
        } else {
            const auto hash = ExtractFile(zip, entry, directory / entry.path, cancelled);
            inventory["files"].push_back({{"path", text::Utf8(entry.path.generic_wstring())},
                {"bytes", entry.bytes}, {"sha256", hash}});
        }
    }
    const auto encoded = inventory.dump();
    Handle output(CreateFileW(Native(directory / InventoryName).c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD written = 0;
    Require(output.value != INVALID_HANDLE_VALUE && encoded.size() <= MAXDWORD &&
        WriteFile(output.value, encoded.data(), static_cast<DWORD>(encoded.size()), &written, nullptr) &&
        written == encoded.size() && FlushFileBuffers(output.value), "cursor-cache");
    output.Close();
    Verified(pack, directory, cancelled);
}
std::string Random() {
    std::array<unsigned char, 16> bytes{};
    Require(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0, "cursor-cache");
    std::string value;
    for (const auto byte : bytes) {
        value += "0123456789abcdef"[byte >> 4];
        value += "0123456789abcdef"[byte & 15];
    }
    return value;
}
fs::path Prepare(const Pack& pack, const fs::path& root, const Cancelled& cancelled,
    const Progress& progress, const Transport& transport) {
    Require(Valid(pack), "cursor-integrity");
    Check(cancelled);
    static std::timed_mutex downloads;
    std::unique_lock lock(downloads, std::defer_lock);
    while (!lock.try_lock_for(std::chrono::milliseconds(20))) Check(cancelled);
    Check(cancelled);
    const auto ready = root / pack.sha256;
    try {
        if (Verified(pack, ready, cancelled)) return ready;
    } catch (...) { Check(cancelled); }
    Check(cancelled);
    Require(Directories(root, true), "cursor-cache");
    const auto work = root / (pack.sha256 + "." + Random() + ".tmp");
    Require(CreateDirectoryW(Native(work).c_str(), nullptr), "cursor-cache");
    struct Cleanup {
        fs::path root, work;
        bool preserve = false;
        ~Cleanup() {
            if (preserve || work.parent_path() != root || !Directories(root, false) ||
                !Directories(work, false)) return;
            std::error_code ignored;
            fs::remove_all(fs::path(Native(work)), ignored);
        }
    } cleanup{root, work};
    const auto archive = work / L"theme.zip", content = work / L"content";
    Require(Directories(content, true), "cursor-cache");
    {
        Handle file(CreateFileW(Native(archive).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        Require(file.value != INVALID_HANDLE_VALUE, "cursor-cache");
        Hash hash;
        std::uint64_t received = 0;
        if (progress) progress(0, pack.size);
        const Sink sink = [&](const void* bytes, std::size_t count) {
            Check(cancelled);
            Require(count <= pack.size - received && count <= MAXDWORD, "cursor-integrity");
            DWORD written = 0;
            Require(!count || (WriteFile(file.value, bytes, static_cast<DWORD>(count), &written, nullptr) &&
                written == count), "cursor-cache");
            hash.Add(bytes, count);
            received += count;
            if (progress) progress(received, pack.size);
        };
        if (transport) transport(sink, cancelled);
        else Download(pack, sink, cancelled);
        Check(cancelled);
        Require(received == pack.size && hash.Finish() == pack.sha256, "cursor-integrity");
        Require(FlushFileBuffers(file.value), "cursor-cache");
    }
    Extract(archive, content, pack, cancelled);
    Check(cancelled);
    if (MoveFileExW(Native(content).c_str(), Native(ready).c_str(), MOVEFILE_WRITE_THROUGH)) return ready;
    try {
        if (Verified(pack, ready, cancelled)) return ready;
    } catch (...) { Check(cancelled); }
    const auto previous = work / L"previous";
    Require(Directories(ready, false) &&
        MoveFileExW(Native(ready).c_str(), Native(previous).c_str(), MOVEFILE_WRITE_THROUGH), "cursor-cache");
    if (MoveFileExW(Native(content).c_str(), Native(ready).c_str(), MOVEFILE_WRITE_THROUGH)) return ready;
    cleanup.preserve = !MoveFileExW(Native(previous).c_str(), Native(ready).c_str(), MOVEFILE_WRITE_THROUGH);
    throw std::runtime_error("cursor-cache");
}

fs::path PrepareWithFallback(const Pack& pack, const fs::path& root, const Cancelled& cancelled,
    const Progress& progress, const Transport& transport, const Transport& fallbackTransport) {
    try {
        return Prepare(pack, root, cancelled, progress, transport);
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()) != "cursor-network" || !fallbackTransport) throw;
        Check(cancelled);
        return Prepare(pack, root, cancelled, progress, fallbackTransport);
    }
}
} // namespace

bool Ready(const Pack& pack, const fs::path& cacheRoot) noexcept {
    try { return Valid(pack) && Verified(pack, cacheRoot / pack.sha256); }
    catch (...) { return false; }
}

fs::path Ensure(const Pack& pack, const fs::path& cacheRoot,
    const Cancelled& cancelled, const Progress& progress) {
    return PrepareWithFallback(pack, cacheRoot, cancelled, progress, {},
        [&](const Sink& sink, const Cancelled& check) { Download(pack, sink, check, true); });
}

fs::path EnsureForTests(const Pack& pack, const fs::path& cacheRoot, const Cancelled& cancelled,
    const Progress& progress, const Transport& transport, const Transport& fallbackTransport) {
    Require(static_cast<bool>(transport), "cursor-network");
    return PrepareWithFallback(pack, cacheRoot, cancelled, progress, transport, fallbackTransport);
}
} // namespace lume::platform::windows::cursor
