#include "apps/settings-shell/wallpaper/wallpaper_topics.h"
#include <iostream>
#include <stdexcept>
#include <unordered_set>

namespace {
using namespace lume;
using remake::IsKnownPortrait;
using remake::ReadPanelIndex;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void Verify() {
    // A validated first range is sufficient. Offset belongs to the gallery.
    const wallpaper::CatalogCursor images{"\"7261434dd45556764673638d986839f1\"", 8192, 16383898};
    auto different = images;
    different.etag = "\"another-revision\"";
    Check(ReadPanelIndex(different, 1, 0, 31).empty(), "reject stale tag");
    different = images;
    ++different.total;
    Check(ReadPanelIndex(different, 0, 0, 31).empty() && ReadPanelIndex({}, 2, 0, 31).empty(),
        "reject mismatched length or absent catalog");
    Check(ReadPanelIndex(images, 3, 0, 31).empty() && ReadPanelIndex(images, 0, 0, 0).empty(),
        "invalid tab and empty request");

    const auto latest = ReadPanelIndex(images, 1, 0, 10000);
    Check(latest.size() == 7882 && latest.front().id == "static-anime-c7f1cd7564d15b3f" &&
        latest[1].id == "static-nature-c0d21f8f90daa053", "newest first, stable within the same upload");
    const std::string base = "https://static.lumedesktop.com/lume/wallpapers/static/";
    Check(latest.front().mediaUrl == base + "images/static-anime-c7f1cd7564d15b3f.jpg" &&
        latest.front().sizeBytes == 1883793 &&
        latest.front().sha256 == "c7f1cd7564d15b3fc10682323a3638a67a1197e3432fddce3e07f7449f9c8f75",
        "download metadata belongs to the new original image");
    Check(latest[24].mediaUrl == base + "images/static-nature-8a2d9b4cbaaafcc1.png" &&
        latest[24].thumbnailUrl == base + "batches/desktop-20261227-b1/thumbnails/static-nature-8a2d9b4cbaaafcc1.jpg" &&
        latest[24].heroThumbnailUrl == latest[24].thumbnailUrl, "PNG original retains its separate JPEG cover");
    Check(latest[144].id == "static-anime-5502e663771e7776" && latest[145].id == "unsplash-cYrMQA7a3Wc" &&
        latest[146].id == "unsplash-h8nxGssjQXs", "the previous batch follows all 145 new images in order");
    Check(latest[145].mediaUrl == base + "images/unsplash-cYrMQA7a3Wc.jpg" &&
        latest[145].sizeBytes == 801431 &&
        latest[145].sha256 == "4c82656b050f2b540e436337bc57910b5f972d9afb4aa407fe5773dee45d4f46",
        "the previous batch retains its original download metadata");
    std::unordered_set<std::string> ids;
    for (const auto& item : latest)
        Check(item.kind == wallpaper::MediaKind::Image && item.previewUrl.empty() &&
            !item.thumbnailUrl.empty() && ids.insert(item.id).second, "unique static images with covers");
    const auto refill = ReadPanelIndex(images, 1, 0, 2221);
    Check(!ids.count("static-nature-02054") && refill.size() == 2221 &&
        refill.back().id == "static-nature-02074", "excluded image does not shorten a requested page");

    const auto portraits = ReadPanelIndex(images, 2, 1, 10000);
    Check(portraits.size() == 448 && portraits.front().id == "static-anime-girl-26042", "portrait date order");
    for (const auto& item : portraits)
        Check(IsKnownPortrait(item.id) && ids.erase(item.id) == 1, "portrait membership and unique ID");
    Check(!IsKnownPortrait("") && !IsKnownPortrait("not-a-wallpaper") &&
        !IsKnownPortrait("static-nature-01493"), "unknown and square IDs are not portrait");

    const auto discovery = ReadPanelIndex(images, 0, 42, 10000);
    const auto first = ReadPanelIndex(images, 0, 42, 31);
    const auto refresh = ReadPanelIndex(images, 0, 43, 31);
    const auto same = [](const auto& a, const auto& b) { return a.id == b.id; };
    Check(discovery.size() == 7194 && first.size() == 31 && refresh.size() == 31 &&
        std::equal(first.begin(), first.end(), discovery.begin(), same) &&
        !std::equal(first.begin(), first.end(), refresh.begin(), same), "stable prefix and reshuffle");
    for (const auto& item : discovery)
        Check(!IsKnownPortrait(item.id) && ids.erase(item.id) == 1, "unique landscape outside portrait list");
    Check(ids.size() == 240 && ids.count("static-nature-01493"), "square images remain in latest only");

    const auto seed = 42u | remake::PanelStarterFlag;
    const auto order = remake::PanelStarterOrder(seed);
    const auto started = ReadPanelIndex(images, 0, seed, 10000);
    const auto shortPage = ReadPanelIndex(images, 0, seed, 2);
    const auto nextPage = ReadPanelIndex(images, 0, seed, 61);
    Check(started.size() == discovery.size() && shortPage.size() == 2 && nextPage.size() == 61 &&
        std::equal(shortPage.begin(), shortPage.end(), started.begin(), same) &&
        std::equal(nextPage.begin(), nextPage.end(), started.begin(), same), "stable starter pages");
    std::unordered_set<std::string> promoted;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& item = started[i];
        Check(item.id == remake::PanelStarterIds.at(order[i]) && promoted.insert(item.id).second &&
            item.thumbnailUrl == "https://static.lumedesktop.com/lume/wallpapers/static/thumbnails/" + item.id + ".jpg",
            "each starter resource maps to one actual CDN cover");
    }
    auto rest = started.begin() + order.size();
    for (const auto& item : discovery) {
        if (promoted.count(item.id)) continue;
        Check(rest != started.end() && same(*rest++, item), "starter promotion preserves remaining shuffle order");
    }
    Check(rest == started.end(), "no repeated starters on later pages");
    Check(ReadPanelIndex(different, 0, seed, 4).empty() && ReadPanelIndex({}, 0, seed, 4).empty(),
        "bundled covers never bypass catalog validation");
    Check(ReadPanelIndex(images, 1, seed, 1).at(0).id == latest.front().id &&
        ReadPanelIndex(images, 2, seed, 1).at(0).id == portraits.front().id, "other tabs ignore starter flag");
}
}

int main() {
    try { Verify(); std::cout << "Wallpaper panel catalog passed\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
