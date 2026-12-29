#include "apps/settings-shell/performance/performance_page.h"
#include "apps/settings-shell/user_storage_page.h"
#include <cstdlib>
#include <iostream>

namespace {
using namespace lume::remake;

void Check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void CheckPreferences() {
    using Settings = PerformancePage::Settings;
    const Settings original{"ignore", "pause", "pause", "pause", "ignore", true, "all", "foreground"};
    Settings saved = original;
    bool writable = true;
    PerformancePage page(saved, [&](const Settings& value) {
        if (!writable) return false;
        saved = value;
        return true;
    });
    page.Refresh("zh-CN");
    PageBounds b{252, 720, 250, 0};
    const float x = b.right - 30;
    Check(!page.Click(nullptr, b, b.left + 15, 73) && !page.Hit(b, x, 45),
        "Neither the title nor the toolbar should trigger reset");
    Check(page.Key(nullptr, b, VK_TAB, b.scroll) && page.Key(nullptr, b, VK_SPACE, b.scroll),
        "The first heading must be operable by keyboard");
    Settings playbackReset;
    playbackReset.displayPausePolicy = original.displayPausePolicy;
    playbackReset.algorithm = original.algorithm;
    Check(saved == playbackReset, "Playback reset changed the display policy");

    // The second heading is below the viewport until scrolled into view.
    saved = original;
    page.Refresh("zh-CN");
    Check(!page.Hit(b, x, 340), "Hidden heading was clickable");
    b.scroll = 200;
    page.SetStatus(true);
    Check(!page.Hit(b, x, 140) && !page.Click(nullptr, b, x, 140), "Busy page accepted another reset");
    page.SetStatus(false);
    writable = false;
    Check(page.Click(nullptr, b, x, 140) && saved == original && *page.Error().simplified,
        "Failed save must preserve the last confirmed settings and show feedback");
    writable = true;
    auto displayReset = original;
    displayReset.displayPausePolicy = Settings{}.displayPausePolicy;
    displayReset.algorithm = Settings{}.algorithm;
    Check(page.Click(nullptr, b, x, 140) && saved == displayReset && !*page.Error().simplified,
        "Retry after scrolling reset the wrong group or left a stale error");
}

void CheckStorageFolders() {
    using Path = std::filesystem::path;
    const Path install = L"R:\\Apps\\Lume", user = L"S-1-5-21-1111-2222-3333-1001";
    const Path folders[]{install / L"Data" / user, install / L"Wallpapers" / user};
    Path opened, initial;
    Path pending[2];
    bool changingMedia = false;
    HRESULT choice = HRESULT_FROM_WIN32(ERROR_CANCELLED);
    bool accessible = true;
    UserStoragePage page([&](bool wallpaper) {
            return UserStoragePage::Folder{folders[wallpaper],pending[wallpaper],false};
        },
        [&](const Path& path) { opened = path; return accessible; },
        [&](bool wallpaper, const Path& parent) {
            changingMedia = wallpaper;
            initial = parent;
            if (SUCCEEDED(choice)) pending[wallpaper] = Path(L"Q:\\New") / (wallpaper ? L"Wallpapers" : L"Data") / user;
            return choice;
        });
    page.Refresh("zh-CN");
    PageBounds b{252, 720, 420, 0};
    const auto data = page.GuideTarget(b, {0, 0});
    const auto changeData = page.GuideTarget(b, {0, 1});
    const auto wallpaper = page.GuideTarget(b, {0, 2});
    const auto changeMedia = page.GuideTarget(b, {0, 3});
    Check(!page.Hit(b, b.right - 18, data.top - 12) && data.bottom == changeData.top &&
          changeData.bottom == wallpaper.top && wallpaper.bottom == changeMedia.top &&
          page.Bottom(b) == changeMedia.bottom, "Each storage row has one change action, without a reset");
    Check(page.Click(nullptr, b, b.right - 12, data.top + 15) && opened == folders[0] &&
          page.Click(nullptr, b, b.right - 80, wallpaper.top + 15) && opened == folders[1],
        "The arrow and the path open the user's actual subfolder on the installed drive");
    Check(page.Click(nullptr,b,b.left+12,changeData.top+12) && !changingMedia && initial==install &&
          pending[0].empty() && !*page.Error().simplified,"Cancelling the folder picker leaves the active stores alone");
    choice = E_FAIL;
    Check(page.Click(nullptr,b,b.left+12,changeMedia.top+12) && changingMedia && *page.Error().simplified,
          "An invalid wallpaper target gives feedback");
    choice = S_OK;
    Check(page.Click(nullptr,b,b.left+12,changeMedia.top+12) && pending[0].empty() && !pending[1].empty() &&
          !*page.Error().simplified && page.Click(nullptr,b,b.left+12,changeMedia.top+12) && initial==L"Q:\\New" &&
          page.Click(nullptr,b,b.right-12,wallpaper.top+12) && opened==folders[1],
          "A pending change seeds the picker while the arrow still opens the active library");
    accessible = false;
    Check(page.Click(nullptr, b, b.left + 10, data.top + 15) && *page.Error().simplified,
        "An inaccessible directory shows feedback when the label is clicked");
    accessible = true;
    page.Refresh("en");
    Check(page.Key(nullptr, b, VK_TAB, b.scroll) && page.Key(nullptr, b, VK_RETURN, b.scroll) &&
            opened == folders[0] && !*page.Error().english && page.Key(nullptr, b, VK_DOWN, b.scroll) &&
            page.Key(nullptr, b, VK_RETURN, b.scroll) && !changingMedia && !pending[0].empty() &&
            page.Key(nullptr, b, VK_DOWN, b.scroll) &&
          page.Key(nullptr, b, VK_SPACE, b.scroll) && opened == folders[1],
        "Keyboard navigation opens either directory and a successful retry clears the error");
}

void CheckChangingRows() {
    SettingsRows rows;
    const PageBounds b{252, 720, 600, 0};
    rows.Group(labels::Preferences, [&] {
        // Some controllers synchronously repopulate the page while saving.
        rows.Clear();
        rows.Group(labels::Materials);
        rows.Disclosure(labels::Materials, [] {});
        rows.SetError(true);
        return true;
    });
    rows.Switch(labels::Startup, true, [](int) { return true; });
    Check(rows.Click(nullptr, b, 695, 73) && *rows.Error().simplified && !rows.NeedsRefresh(),
        "Reset overwrote the refreshed page state");
    Check(!rows.Hit(b, 695, 73) && rows.Hit(b, 695, 105), "Navigation-only group retained a reset action");
}
}

int main() {
    CheckPreferences();
    CheckStorageFolders();
    CheckChangingRows();
    return 0;
}
