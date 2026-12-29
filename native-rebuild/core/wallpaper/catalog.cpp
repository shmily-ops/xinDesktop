#include "core/wallpaper/catalog.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "vendor/nlohmann/json.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace lume::wallpaper {
namespace {
using Json = nlohmann::json;
std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}
std::string Text(const Json& item, const char* key, std::size_t max = 4096) {
    auto found = item.find(key);
    if (found == item.end() || found->is_null()) return {};
    if (!found->is_string()) throw std::invalid_argument("field type");
    auto value = found->get<std::string>();
    if (value.size() > max || value.find('\0') != std::string::npos)
        throw std::invalid_argument("field length");
    return value;
}
std::uint64_t Number(const Json& item, const char* key, std::uint64_t max) {
    auto found = item.find(key);
    if (found == item.end() || found->is_null()) return 0;
    if (!found->is_number_integer() || (found->is_number_integer() && found->get<double>() < 0))
        throw std::invalid_argument("number type");
    const auto value = found->get<std::uint64_t>();
    if (value > max) throw std::invalid_argument("number range");
    return value;
}
std::string First(const Json& item, std::initializer_list<const char*> keys) {
    for (auto key : keys) {
        auto value = Text(item, key);
        if (!value.empty()) return value;
    }
    return {};
}
bool VideoExtension(const std::string& ext) {
    return ext == ".mp4" || ext == ".webm" || ext == ".mov" || ext == ".m4v" ||
        ext == ".mkv" || ext == ".avi";
}
// Optional catalog metadata must not invalidate otherwise usable media or
// older caches. Accept the publisher's UTC format, with or without fractions.
std::string CreatedAt(const Json& record) {
    const auto field = record.find("createdAt");
    if (field == record.end() || !field->is_string()) return {};
    const auto& text = field->get_ref<const std::string&>();
    if (text.size() < 20 || text.size() > 30 || text.back() != 'Z' ||
        text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':' ||
        (text.size() > 20 && (text.size() < 22 || text[19] != '.'))) return {};
    const auto digits = [&](std::size_t at, std::size_t size) {
        int number = 0;
        for (auto i = at; i < at + size; ++i) {
            if (text[i] < '0' || text[i] > '9') return -1;
            number = number * 10 + text[i] - '0';
        }
        return number;
    };
    const int year = digits(0, 4), month = digits(5, 2), day = digits(8, 2);
    const int hour = digits(11, 2), minute = digits(14, 2), second = digits(17, 2);
    constexpr int days[]{0,31,28,31,30,31,30,31,31,30,31,30,31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (year < 1 || month < 1 || month > 12 || day < 1 || day > days[month] + (month == 2 && leap) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return {};
    std::string fraction;
    if (text.size() > 20) {
        if (digits(20, text.size() - 21) < 0) return {};
        fraction = text.substr(20, text.size() - 21);
    }
    fraction.resize(3, '0');
    return text.substr(0, 19) + "." + fraction + "Z";
}
} // namespace

std::string NormalizeOfficialUrl(const std::string& value) noexcept {
    try {
        if (value.empty() || value.size() > 4096 ||
            value.find_first_of("\\\r\n\t#") != std::string::npos) return {};
        for (unsigned char ch : value) if (ch < 32 || ch == 127) return {};
        const auto schemeEnd = value.find("://");
        if (schemeEnd == std::string::npos) return {};
        auto scheme = Lower(value.substr(0, schemeEnd));
        const auto authorityStart = schemeEnd + 3;
        const auto pathStart = value.find_first_of("/?", authorityStart);
        auto authority = Lower(value.substr(authorityStart, pathStart - authorityStart));
        if (authority.find('@') != std::string::npos || authority.empty()) return {};
        const auto port = authority.find(':');
        if (port != std::string::npos) {
            if (authority.substr(port) != ":443" || scheme != "https") return {};
            authority.resize(port);
        }
        if (authority != "static.lumedesktop.com" &&
            authority != "lume-12345-1444884137.cos.ap-nanjing.myqcloud.com") return {};
        if (scheme == "http" && authority == "static.lumedesktop.com") scheme = "https";
        if (scheme != "https" || pathStart == std::string::npos || value[pathStart] != '/') return {};
        const auto suffix = value.substr(pathStart);
        if (suffix.rfind("/lume/", 0) != 0) return {};
        const auto path = suffix.substr(0, suffix.find('?'));
        std::string decoded;
        decoded.reserve(path.size());
        auto hex = [](unsigned char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
            return -1;
        };
        for (std::size_t index = 0; index < path.size(); ++index) {
            if (path[index] != '%') { decoded.push_back(path[index]); continue; }
            if (index + 2 >= path.size()) return {};
            const auto high = hex(path[index + 1]), low = hex(path[index + 2]);
            if (high < 0 || low < 0) return {};
            const auto ch = static_cast<unsigned char>((high << 4) | low);
            if (ch < 32 || ch == 127 || ch == '/' || ch == '\\' || ch == '%' ||
                ch == '?' || ch == '#') return {};
            decoded.push_back(static_cast<char>(ch)); index += 2;
        }
        for (std::size_t start = 0; start <= decoded.size();) {
            const auto end = decoded.find('/', start);
            const auto segment = decoded.substr(start, end - start);
            if (segment == "." || segment == "..") return {};
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return "https://static.lumedesktop.com" + suffix;
    } catch (...) { return {}; }
}

std::string MediaExtension(const CatalogItem& item) noexcept {
    try {
        const auto url = item.mediaUrl.substr(0, item.mediaUrl.find_first_of("?#"));
        const auto dot = url.find_last_of('.');
        if (dot == std::string::npos || url.find('/', dot) != std::string::npos) return {};
        auto ext = Lower(url.substr(dot));
        if (VideoExtension(ext) || ext == ".jpg" || ext == ".jpeg" || ext == ".png" ||
            ext == ".webp" || ext == ".gif" || ext == ".bmp" || ext == ".avif") return ext;
        return {};
    } catch (...) { return {}; }
}

bool IsSafeCatalogTag(const std::string& tag) noexcept {
    if (tag.size() < 3 || tag.size() > 130 || tag.front() != '"' || tag.back() != '"') return false;
    return std::all_of(tag.begin() + 1, tag.end() - 1, [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '.' || ch == '-' || ch == '_';
    });
}

namespace {
// Network records, cached records and freshly saved items must pass the same
// checks, including IDs later hidden by the official presentation policy.
const char* ReadRecord(const Json& record, std::set<std::string>& ids, CatalogItem& item) noexcept {
    try {
        if (!record.is_object()) return "WALLPAPER_CATALOG_ITEM";
        item.id = Text(record, "id", 96);
        if (!IsSafeWallpaperId(item.id) || !ids.insert(Lower(item.id)).second)
            return "WALLPAPER_CATALOG_ID";
        item.title = First(record, {"displayName", "title"});
        if (item.title.empty()) item.title = item.id;
        if (item.title.size() > 512) return "WALLPAPER_CATALOG_TITLE";
        item.mediaUrl = NormalizeOfficialUrl(First(record,
            {"downloadUrl", "fullImageUrl", "imageUrl", "originalUrl", "sourceUrl"}));
        const auto thumbnail = First(record, {"previewThumbnailUrl", "thumbnailUrl", "heroThumbnailUrl"});
        item.thumbnailUrl = thumbnail.empty() ? std::string{} : NormalizeOfficialUrl(thumbnail);
        const auto hero = Text(record, "heroThumbnailUrl");
        item.heroThumbnailUrl = hero.empty() ? std::string{} : NormalizeOfficialUrl(hero);
        const auto preview = Text(record, "previewUrl");
        item.previewUrl = preview.empty() ? std::string{} : NormalizeOfficialUrl(preview);
        if (item.mediaUrl.empty() || (!thumbnail.empty() && item.thumbnailUrl.empty()) ||
            (!hero.empty() && item.heroThumbnailUrl.empty()) || (!preview.empty() && item.previewUrl.empty()))
            return "WALLPAPER_CATALOG_URL";
        const auto cachedRank = record.find("homeOrder");
        if (cachedRank != record.end()) {
            if (!cachedRank->is_number_integer() || cachedRank->get<double>() < 0)
                return "WALLPAPER_CATALOG_HOME_ORDER";
            item.homeOrder = static_cast<std::uint32_t>(Number(record, "homeOrder", kMaxLibraryItems - 1));
        }
        const auto ext = MediaExtension(item);
        if (ext.empty()) return "WALLPAPER_CATALOG_MEDIA_TYPE";
        item.kind = VideoExtension(ext) ? MediaKind::Video : MediaKind::Image;
        item.width = static_cast<std::uint32_t>(Number(record, "width", 32768));
        item.height = static_cast<std::uint32_t>(Number(record, "height", 32768));
        item.createdAt = CreatedAt(record);
        item.category = Text(record,"category",32);
        item.sizeBytes = Number(record, "sizeBytes", kMaxWallpaperBytes);
        if (!item.sizeBytes) return "WALLPAPER_CATALOG_MEDIA_SIZE";
        item.sha256 = Lower(Text(record, "sha256", 80));
        if (item.sha256.rfind("sha256:", 0) == 0) item.sha256.erase(0, 7);
        if (item.sha256.size() != 64 || !std::all_of(item.sha256.begin(), item.sha256.end(),
            [](unsigned char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); }))
            return "WALLPAPER_CATALOG_SHA256";
        return nullptr;
    } catch (...) { return "WALLPAPER_CATALOG_INVALID"; }
}

CatalogResult ReadCatalog(const std::string& text, Json& root) {
    using Event = Json::parse_event_t;
    CatalogResult result;
    std::set<std::string> ids;
    bool records = false;
    std::size_t count = 0;
    root = Json::parse(text, [&](int depth, Event event, Json& value) {
        if (depth > 24) throw std::invalid_argument("catalog depth");
        if (depth == 1) {
            if (event == Event::key) records = value == "wallpapers";
            else if (records && event == Event::array_start) {
                // Match JSON's last-value-wins behavior for a repeated root key.
                result = {}; ids.clear(); count = 0;
            } else records = false;
        }
        if (!records || depth != 2 || (event != Event::object_end &&
            event != Event::array_end && event != Event::value)) return true;
        if (++count > kMaxLibraryItems) result.error = "WALLPAPER_CATALOG_SCHEMA";
        else if (result.error.empty()) {
            CatalogItem item;
            if (const auto error = ReadRecord(value, ids, item)) result.error = error;
            else result.items.push_back(std::move(item));
        }
        // The typed record owns its strings. Discard the completed JSON child
        // immediately; keep only the root metadata, which may follow the array.
        return false;
    });
    if (!root.is_object() || !root.contains("wallpapers") || !root["wallpapers"].is_array())
        return {{}, "WALLPAPER_CATALOG_SCHEMA"};
    std::map<std::string, std::uint32_t> homeOrder;
    const auto covers = root.find("carouselCoverOrder");
    if (covers != root.end()) {
        if (!covers->is_array() || covers->size() > kMaxLibraryItems)
            return {{}, "WALLPAPER_CATALOG_HOME_ORDER"};
        for (std::size_t rank = 0; rank < covers->size(); ++rank) {
            const auto& value = (*covers)[rank];
            if (!value.is_string()) return {{}, "WALLPAPER_CATALOG_HOME_ORDER"};
            const auto id = value.get<std::string>();
            if (!IsSafeWallpaperId(id) ||
                !homeOrder.emplace(Lower(id), static_cast<std::uint32_t>(rank)).second)
                return {{}, "WALLPAPER_CATALOG_HOME_ORDER"};
        }
    }
    if (!result.error.empty()) return {{}, std::move(result.error)};
    // The explicit root order is authoritative. Missing IDs retain a rank gap.
    if (covers != root.end()) {
        for (auto& item : result.items) {
            item.homeOrder.reset();
            const auto rank = homeOrder.find(Lower(item.id));
            if (rank != homeOrder.end()) item.homeOrder = rank->second;
        }
    }
    return result;
}
} // namespace

CatalogResult ParseCatalog(const std::string& json) noexcept {
    try {
        if (json.empty() || json.size() > kMaxCatalogBytes) return {{}, "WALLPAPER_CATALOG_SIZE"};
        Json root;
        return ReadCatalog(json, root);
    } catch (...) { return {{}, "WALLPAPER_CATALOG_INVALID"}; }
}

namespace {
// Only locate separators. Never interpret a partial UTF-8 string or trust
// fields here: ParseCatalog validates the complete prefix and every record.
std::size_t LastRecordSeparator(const std::string& bytes, bool first) {
    std::string closers = first ? "" : "}]";
    bool quoted = false, records = !first;
    std::size_t key = 0, comma = std::string::npos;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const char ch = bytes[i];
        if (quoted) {
            if (ch == '\\') ++i;
            else if (ch == '"') quoted = false;
        } else if (ch == '"') {
            if (closers.size() == 1) key = i;
            quoted = true;
        } else if (ch == '[' || ch == '{') {
            if (ch == '[' && closers == "}" && bytes.compare(key, 12, "\"wallpapers\"") == 0)
                records = true;
            if (closers.size() > 24) throw std::invalid_argument("catalog depth");
            closers += ch == '[' ? ']' : '}';
        } else if (ch == ']' || ch == '}') {
            if (closers.empty() || closers.back() != ch) throw std::invalid_argument("catalog structure");
            // Leave the final record and any trailing root metadata together
            // for the last request, even if the current range includes ']'.
            if (records && closers.size() == 2) break;
            closers.pop_back();
        } else if (records && closers.size() == 2 && ch == ',') comma = i;
    }
    return comma;
}
}

CatalogResult ParseCatalogSlice(const std::string& bytes, CatalogCursor start, bool images) noexcept {
    try {
        if (bytes.empty() || !IsSafeCatalogTag(start.etag) || start.total > kMaxCatalogBytes ||
            start.offset >= start.total || bytes.size() > start.total - start.offset)
            return {{}, "WALLPAPER_RANGE_MISMATCH"};
        const bool first = start.offset == 0;
        const bool last = bytes.size() == start.total - start.offset;
        const auto record = bytes.find_first_not_of(" \r\n\t");
        if (!first && (record == std::string::npos || bytes[record] != '{'))
            return {{}, "WALLPAPER_CATALOG_INVALID"};
        std::string page = first ? "" : "{\"wallpapers\":[";
        if (last) {
            page += bytes;
            start.offset = start.total;
        } else {
            const auto comma = LastRecordSeparator(bytes, first);
            if (comma == std::string::npos) return {{}, "WALLPAPER_RANGE_UNSUPPORTED"};
            page.append(bytes, 0, comma);
            page += "]}";
            const auto next = bytes.find_first_not_of(" \r\n\t", comma + 1);
            if (next != std::string::npos && bytes[next] != '{') return {{}, "WALLPAPER_CATALOG_INVALID"};
            start.offset += std::min(next, bytes.size());
        }
        auto result = ParseCatalog(page);
        if (!result.error.empty()) return result;
        if (!last && result.items.empty()) return {{}, "WALLPAPER_CATALOG_INVALID"};
        for (const auto& item : result.items) {
            if ((item.kind == MediaKind::Image) != images) return {{}, "WALLPAPER_CATALOG_COLLECTION"};
        }
        ApplyOfficialCatalogPolicy(result.items);
        result.imageCatalogLoaded = images;
        result.videoCatalogLoaded = !images;
        result.cursor = std::move(start);
        return result;
    } catch (...) { return {{}, "WALLPAPER_CATALOG_INVALID"}; }
}

void ApplyOfficialCatalogPolicy(std::vector<CatalogItem>& items) {
    items.erase(std::remove_if(items.begin(), items.end(), [](const auto& item) {
        const auto id = Lower(item.id);
        return id == "media-player" || id == "wlop-2-2" ||
            id == "hatsune-miku-night-beach" || id == "3d-snowflakes" ||
            id == "static-nature-02054" || id == "4k-retrolake-v.13.6" ||
            id == "in-the-early-morning-forest" || id == "ender-pikachu-pokemon-wuhd-4k" ||
            id == "wallpaper-8c26bc6d" || id == "snowy-forest";
    }), items.end());
    for (auto& item : items) {
        const auto id = Lower(item.id);
        if (id == "forest-2") item.title = "Forest";
        else if (id == "eb-sunflower-girl") item.title = "Sunflower Girl";
    }
}

namespace {
namespace fs = std::filesystem;
std::atomic<std::uint64_t> cacheSequence{0};
Json CachedItem(const CatalogItem& item) {
    Json result = {{"id", item.id}, {"title", item.title}, {"thumbnailUrl", item.thumbnailUrl},
        {"downloadUrl", item.mediaUrl}, {"width", item.width}, {"height", item.height},
        {"sizeBytes", item.sizeBytes}, {"sha256", item.sha256}};
    if (!item.heroThumbnailUrl.empty()) result["heroThumbnailUrl"] = item.heroThumbnailUrl;
    if (!item.previewUrl.empty()) result["previewUrl"] = item.previewUrl;
    if (!item.createdAt.empty()) result["createdAt"] = item.createdAt;
    if (!item.category.empty()) result["category"] = item.category;
    if (item.homeOrder) result["homeOrder"] = *item.homeOrder;
    return result;
}
CatalogCacheStatus CacheError(const char* error) { return {false, false, error}; }
bool ValidCursor(const CatalogCursor& cursor, bool images, bool videos) {
    // Each ETag and offset belongs to one manifest, never a merged catalog.
    return images != videos && IsSafeCatalogTag(cursor.etag) && cursor.offset > 0 &&
        cursor.offset <= cursor.total && cursor.total <= kMaxCatalogBytes;
}
bool WriteCache(const fs::path& path, std::string buffer, const std::vector<CatalogItem>& items) {
#ifdef _WIN32
    const auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    struct FileGuard { HANDLE handle; ~FileGuard() { CloseHandle(handle); } } guard{file};
    const auto write = [&] {
        DWORD written = 0;
        return WriteFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &written, nullptr) &&
            written == buffer.size();
    };
#else
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    const auto write = [&] {
        return static_cast<bool>(file.write(buffer.data(), static_cast<std::streamsize>(buffer.size())));
    };
#endif
    // Keep the staging file atomic without retaining a second full manifest.
    auto bytes = buffer.size() + 2; // final ]}
    for (std::size_t index = 0; index < items.size(); ++index) {
        const auto record = CachedItem(items[index]).dump();
        bytes += record.size() + (index != 0);
        if (bytes > kMaxCatalogBytes) return false;
        if (index) buffer += ',';
        buffer += record;
        if (buffer.size() >= 64 * 1024) {
            if (!write()) return false;
            buffer.clear();
        }
    }
    buffer += "]}";
    if (!write()) return false;
#ifdef _WIN32
    return FlushFileBuffers(file) != FALSE;
#else
    return static_cast<bool>(file.flush());
#endif
}
bool ReplaceCache(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::error_code error; fs::rename(from, to, error); return !error;
#endif
}
}

CatalogCache::CatalogCache(std::string root) {
    try {
        if (!root.empty() && root.find('\0') == std::string::npos)
            root_ = fs::absolute(fs::u8path(root)).lexically_normal().u8string();
    } catch (...) {}
}
CatalogCacheStatus CatalogCache::Load() noexcept {
    try {
        if (root_.empty()) return CacheError("WALLPAPER_CATALOG_CACHE_ROOT");
        const auto path = fs::u8path(root_) / "catalog-cache.json";
        if (!fs::exists(path)) return {true, false, {}};
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) return CacheError("WALLPAPER_CATALOG_CACHE_READ");
        const auto size = input.tellg();
        if (size <= 0 || static_cast<std::uint64_t>(size) > kMaxCatalogBytes)
            return CacheError("WALLPAPER_CATALOG_CACHE_SIZE");
        std::string text(static_cast<std::size_t>(size), '\0');
        input.seekg(0);
        if (!input.read(text.data(), static_cast<std::streamsize>(text.size())))
            return CacheError("WALLPAPER_CATALOG_CACHE_READ");
        Json root;
        auto parsed = ReadCatalog(text, root);
        if (!root.is_object() || !root.contains("version") || !root["version"].is_number_integer() ||
            root["version"] != 1 || !root.contains("imageCatalogLoaded") ||
            !root["imageCatalogLoaded"].is_boolean() || !root.contains("videoCatalogLoaded") ||
            !root["videoCatalogLoaded"].is_boolean())
            return CacheError("WALLPAPER_CATALOG_CACHE_SCHEMA");
        const auto images = root["imageCatalogLoaded"].get<bool>();
        const auto videos = root["videoCatalogLoaded"].get<bool>();
        if (!images && !videos) return CacheError("WALLPAPER_CATALOG_CACHE_SCHEMA");
        CatalogCursor cursor;
        if (const auto entry = root.find("cursor"); entry != root.end()) {
            if (!entry->is_object()) return CacheError("WALLPAPER_CATALOG_CACHE_SCHEMA");
            cursor = {Text(*entry, "etag", 130), Number(*entry, "offset", kMaxCatalogBytes),
                Number(*entry, "total", kMaxCatalogBytes)};
            if (!ValidCursor(cursor, images, videos)) return CacheError("WALLPAPER_CATALOG_CACHE_SCHEMA");
        }
        if (!parsed.error.empty()) return CacheError("WALLPAPER_CATALOG_CACHE_CATALOG");
        for (const auto& item : parsed.items) {
            if ((item.kind == MediaKind::Image && !images) || (item.kind == MediaKind::Video && !videos))
                return CacheError("WALLPAPER_CATALOG_CACHE_COLLECTION");
        }
        ApplyOfficialCatalogPolicy(parsed.items);
        items_ = std::move(parsed.items);
        cursor_ = std::move(cursor);
        imageCatalogLoaded_ = images; videoCatalogLoaded_ = videos;
        return {true, true, {}};
    } catch (...) { return CacheError("WALLPAPER_CATALOG_CACHE_INVALID"); }
}
CatalogCacheStatus CatalogCache::Save(const CatalogResult& refreshed) noexcept {
    fs::path staging;
    auto cleanup = [&] { if (!staging.empty()) { std::error_code error; fs::remove(staging, error); } };
    try {
        if (root_.empty()) return CacheError("WALLPAPER_CATALOG_CACHE_ROOT");
        if (!refreshed.imageCatalogLoaded && !refreshed.videoCatalogLoaded)
            return CacheError("WALLPAPER_CATALOG_CACHE_NO_REFRESH");
        const auto retained = [&](const CatalogItem& item) {
            return (item.kind == MediaKind::Image && !refreshed.imageCatalogLoaded) ||
                (item.kind == MediaKind::Video && !refreshed.videoCatalogLoaded);
        };
        const auto count = std::count_if(items_.begin(), items_.end(), retained) + refreshed.items.size();
        if (count > kMaxLibraryItems) return CacheError("WALLPAPER_CATALOG_CACHE_SIZE");
        for (const auto& item : refreshed.items) {
            const auto extension = MediaExtension(item);
            if (retained(item) || extension.empty() || (VideoExtension(extension) != (item.kind == MediaKind::Video)))
                return CacheError("WALLPAPER_CATALOG_CACHE_COLLECTION");
        }
        const auto images = imageCatalogLoaded_ || refreshed.imageCatalogLoaded;
        const auto videos = videoCatalogLoaded_ || refreshed.videoCatalogLoaded;
        auto cursor = refreshed.cursor;
        Json metadata = {{"version", 1}, {"imageCatalogLoaded", images}, {"videoCatalogLoaded", videos}};
        if (cursor.offset || cursor.total || !cursor.etag.empty()) {
            if (!ValidCursor(cursor, images, videos)) return CacheError("WALLPAPER_CATALOG_CACHE_SCHEMA");
            metadata["cursor"] = {{"etag", cursor.etag}, {"offset", cursor.offset}, {"total", cursor.total}};
        }
        auto header = metadata.dump();
        header.pop_back();
        header += ",\"wallpapers\":[";
        std::vector<CatalogItem> next;
        next.reserve(count);
        std::set<std::string> ids;
        // Account for the input size before normalization and curation, even
        // when an entry will be hidden or a URL rewritten to a shorter form.
        auto bytes = header.size() + 2;
        const auto append = [&](const CatalogItem& item) {
            const auto record = CachedItem(item);
            CatalogItem normalized;
            if (ReadRecord(record, ids, normalized)) return false;
            bytes += record.dump().size() + !next.empty();
            if (bytes > kMaxCatalogBytes) return false;
            next.push_back(std::move(normalized));
            return true;
        };
        for (const auto& item : items_) {
            if (retained(item) && !append(item)) return CacheError("WALLPAPER_CATALOG_CACHE_CATALOG");
        }
        for (const auto& item : refreshed.items) {
            if (!append(item)) return CacheError("WALLPAPER_CATALOG_CACHE_CATALOG");
        }
        ApplyOfficialCatalogPolicy(next);
        const auto directory = fs::u8path(root_);
        fs::create_directories(directory);
        staging = directory / ("catalog-cache.json." +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(++cacheSequence) + ".tmp");
        if (!WriteCache(staging, std::move(header), next)) { cleanup(); return CacheError("WALLPAPER_CATALOG_CACHE_WRITE"); }
        if (!ReplaceCache(staging, directory / "catalog-cache.json")) {
            cleanup(); return CacheError("WALLPAPER_CATALOG_CACHE_REPLACE");
        }
        items_ = std::move(next);
        cursor_ = std::move(cursor);
        imageCatalogLoaded_ = images; videoCatalogLoaded_ = videos;
        return {true, true, {}};
    } catch (...) { cleanup(); return CacheError("WALLPAPER_CATALOG_CACHE_SAVE"); }
}
} // namespace lume::wallpaper
