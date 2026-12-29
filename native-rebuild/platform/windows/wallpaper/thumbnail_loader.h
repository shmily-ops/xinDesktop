#pragma once

#include "platform/windows/wallpaper/static_image.h"

#include <functional>
#include <memory>
#include <string>

namespace lume::platform::windows::wallpaper {

// UI thread: request only the visible covers between BeginFrame and EndFrame.
// The returned BGRA bitmap may be smaller than the requested display bounds.
// A ready message carries no payload; repaint to retrieve the current image.
class ThumbnailLoader final {
public:
    ThumbnailLoader();
    ~ThumbnailLoader();
    ThumbnailLoader(const ThumbnailLoader&) = delete;
    ThumbnailLoader& operator=(const ThumbnailLoader&) = delete;

    void SetCacheDirectory(const std::string& path);
    // Each tab retains only its last visible cards. Preview covers both tabs
    // without replacing their working sets.
    enum class View { Library, Mine, Preview };
    void BeginFrame(HWND owner, UINT readyMessage, View view = View::Library);
    // A moving viewport can keep its current images without starting more loads.
    std::shared_ptr<const StaticImage> Get(const std::string& source, int width, int height,
        bool preview = false, bool allowLoad = true);
    // Cards may fall back to a local still. Open its read-only stream on
    // a worker, and keep neither the reader nor plaintext in the cover cache.
    using Original = std::function<StaticImageSource()>;
    std::shared_ptr<const StaticImage> GetOriginal(const std::string& key, int width, int height,
        const Original& open, bool allowLoad = true, bool preview = true);
    // Prepared rows are not part of a hidden tab's retained viewport.
    std::shared_ptr<const StaticImage> Preload(const std::string& source, int width, int height, bool allowLoad);
    // Read an already decoded image without scheduling or retaining a job.
    std::shared_ptr<const StaticImage> Peek(const std::string& source, bool preview = false) const;
    bool Failed(const std::string& source, int width, int height, bool preview = false) const;
    void RetryFailed(const std::string& source = {});
    // Reserve the current viewport's pixel demand before all cards are scheduled.
    // Both tabs and prepared rows share one bounded cache.
    void EndFrame(std::size_t expectedCardPixels = 0, bool downloading = false);
    void Clear();

private:
    std::shared_ptr<const StaticImage> Lookup(const std::string& source, int width, int height,
        bool preview, bool allowLoad, bool onScreen, const Original& open = {});
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace lume::platform::windows::wallpaper
