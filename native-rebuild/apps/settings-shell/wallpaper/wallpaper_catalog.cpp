#include "apps/settings-shell/wallpaper/wallpaper_topics.h"

#include <iterator>
#include <random>

namespace lume::remake {
namespace {
using Topic = WallpaperTopic;
constexpr ReviewedWallpaper Catalog[] = {
#include "apps/settings-shell/wallpaper/wallpaper_catalog.inc"
};
struct IndexedRow {
    const char *id, *title;
    std::uint64_t bytes;
    const char *hash, *media;
    std::uint32_t width = 0, height = 0;
    const char *preview = nullptr, *thumbnail = nullptr, *hero = nullptr;
};
#include "apps/settings-shell/wallpaper/wallpaper_index.inc"

struct PanelGroup {
    const IndexedRow* rows;
    std::size_t size;
};
#include "apps/settings-shell/wallpaper/wallpaper_panel_index.inc"

constexpr std::uint16_t Portrait = 0x8000, Square = 0x4000;
const IndexedRow* PanelRow(std::uint16_t code) {
    std::size_t offset = code & 0x3fff;
    for (const auto& group : panelGroups) {
        if (offset < group.size) return &group.rows[offset];
        offset -= group.size;
    }
    return nullptr;
}

void PromoteStarterCovers(std::vector<std::uint16_t>& rows, unsigned seed) {
    // Resolve IDs once, not by a fixed index that would drift on a catalog refresh.
    static const auto codes = [] {
        std::array<std::uint16_t, PanelStarterIds.size()> result{};
        result.fill(0xffff);
        std::size_t found = 0;
        for (const auto code : panelNewest) {
            if (code & (Portrait | Square)) continue;
            const auto* row = PanelRow(code);
            if (!row) continue;
            const auto match = std::find(PanelStarterIds.begin(), PanelStarterIds.end(), std::string_view(row->id));
            if (match == PanelStarterIds.end()) continue;
            result[match - PanelStarterIds.begin()] = code;
            if (++found == result.size()) break;
        }
        return result;
    }();
    auto front = rows.begin();
    for (const auto index : PanelStarterOrder(seed)) {
        const auto item = std::find(front, rows.end(), codes[index]);
        if (item == rows.end()) continue;
        std::rotate(front, item, item + 1);
        ++front;
    }
}

void Append(std::vector<wallpaper::CatalogItem>& items, const IndexedRow& row) {
    const bool video = row.preview != nullptr;
    const std::string base = video ? "https://static.lumedesktop.com/lume/wallpapers/official/" :
                                     "https://static.lumedesktop.com/lume/wallpapers/static/";
    const auto cover = [&](const char* path, const char* folder) {
        if (path) return *path ? base + path : std::string{};
        return base + folder + row.id + ".jpg";
    };
    auto& item = items.emplace_back();
    item.id = row.id;
    item.title = row.title;
    item.kind = video ? wallpaper::MediaKind::Video : wallpaper::MediaKind::Image;
    item.mediaUrl = base + row.media;
    item.thumbnailUrl = cover(row.thumbnail,"thumbnails/");
    item.heroThumbnailUrl = cover(row.hero,"hero-thumbnails/");
    if (video) item.previewUrl = base + row.preview;
    item.width = row.width;
    item.height = row.height;
    item.sizeBytes = row.bytes;
    item.sha256 = row.hash;
}

template<std::size_t N>
std::vector<wallpaper::CatalogItem> Expand(const IndexedRow (&rows)[N]) {
    std::vector<wallpaper::CatalogItem> items;
    items.reserve(N);
    for (const auto& row : rows) Append(items, row);
    wallpaper::ApplyOfficialCatalogPolicy(items);
    return items;
}
} // namespace

std::array<unsigned, 4> PanelStarterOrder(unsigned seed) {
    std::array<unsigned, 4> order{0, 1, 2, 3};
    std::shuffle(order.begin(), order.end(), std::mt19937(seed & ~PanelStarterFlag));
    return order;
}

std::vector<wallpaper::CatalogItem> ReadPanelIndex(const wallpaper::CatalogCursor& images,
    unsigned tab, unsigned seed, std::size_t count) {
    if (!count || tab > 2 || images.etag != staticTag || images.total != staticBytes) return {};
    const auto* first = std::begin(panelNewest);
    const auto* last = std::end(panelNewest);
    std::vector<std::uint16_t> shuffled;
    if (tab == 0) {
        // Shuffle only compact row numbers. Every larger request for the same
        // seed keeps the earlier prefix, including after policy exclusions.
        shuffled.reserve(std::size(panelNewest));
        for (const auto code : panelNewest) if (!(code & (Portrait | Square))) shuffled.push_back(code);
        if (shuffled.empty()) return {};
        std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(seed & ~PanelStarterFlag));
        if (seed & PanelStarterFlag) PromoteStarterCovers(shuffled, seed);
        first = shuffled.data();
        last = first + shuffled.size();
    }
    std::vector<wallpaper::CatalogItem> items;
    items.reserve(std::min(count, tab == 2 ? std::size(panelPortraitIds) : std::size(panelNewest)));
    while (first != last && items.size() < count) {
        while (first != last && items.size() < count) {
            const auto code = *first++;
            if (tab == 2 && !(code & Portrait)) continue;
            const auto* row = PanelRow(code);
            if (!row || row->preview) return {};
            Append(items, *row);
        }
        // Refill if an otherwise full page contained a suppressed entry.
        wallpaper::ApplyOfficialCatalogPolicy(items);
    }
    return items;
}

bool IsKnownPortrait(std::string_view id) {
    const auto end = std::end(panelPortraitIds);
    const auto it = std::lower_bound(std::begin(panelPortraitIds), end, id,
        [](std::uint16_t code, std::string_view key) {
            const auto* row = PanelRow(code);
            return row && std::string_view(row->id) < key;
        });
    const auto* row = it == end ? nullptr : PanelRow(*it);
    return row && id == row->id;
}

std::vector<wallpaper::CatalogItem> ReadIndexedTopic(unsigned topic,
    const wallpaper::CatalogCursor& videos, const wallpaper::CatalogCursor& images) {
    if (videos.etag != officialTag || videos.total != officialBytes ||
        images.etag != staticTag || images.total != staticBytes) return {};
    switch (static_cast<Topic>(topic)) {
    case Topic::Nature: return Expand(NatureRows);
    case Topic::City: return Expand(CityRows);
    case Topic::Anime: return Expand(AnimeRows);
    case Topic::Games: return Expand(GamesRows);
    case Topic::Space: return Expand(SpaceRows);
    case Topic::Cars: return Expand(CarsRows);
    case Topic::People: return Expand(PeopleRows);
    case Topic::Animals: return Expand(AnimalsRows);
    case Topic::Abstract: return Expand(AbstractRows);
    default: return {};
    }
}

const ReviewedWallpaper* FindReviewedWallpaper(std::string_view id) {
    const auto end = std::end(Catalog);
    const auto it = std::lower_bound(std::begin(Catalog), end, id,
        [](const ReviewedWallpaper& entry, std::string_view key) { return entry.id < key; });
    return it != end && it->id == id ? it : nullptr;
}
} // namespace lume::remake
