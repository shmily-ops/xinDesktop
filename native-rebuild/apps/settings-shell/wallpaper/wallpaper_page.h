#pragma once
#include "apps/settings-shell/wallpaper/visible_image_cache.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/wallpaper/wallpaper_topics.h"
#include "apps/settings-shell/wallpaper/wallpaper_playlist.h"
#include "apps/settings-shell/wallpaper/preview_icons.h"
#include "apps/settings-shell/wallpaper/preview_glass.h"
#include "apps/settings-shell/wallpaper/screen_picker.h"
#include <array>
#include "platform/windows/wallpaper/thumbnail_loader.h"
#include "platform/windows/moments/moments_player.h"
#include <optional>
#include <unordered_map>

namespace lume::remake {

class WallpaperPage final : public SettingsPage {
public:
    using Capture = std::function<Microsoft::WRL::ComPtr<ID2D1Bitmap>(float)>;
    WallpaperPage(WallpaperController& controller, const MaterialSettings& materials,
        float& scroll, std::function<void(bool)> preview, Capture capture, WallpaperPlaylist& playlist,
        std::function<bool()> confirmRemove)
        : controller_(controller), materials_(materials), scroll_(scroll), preview_(std::move(preview)),
          capture_(std::move(capture)), playlist_(playlist), confirmRemove_(std::move(confirmRemove)) {}
    void Show(HWND owner, UINT imageReady, bool detail);
    void SetCacheDirectory(const std::string& path) { images_.SetCacheDirectory(path); }
    void Hide();
    void Park();
    bool Parked() const { return parked_; }
    const platform::windows::wallpaper::ThumbnailLoader& Covers() const { return images_; }
    void Warm(HWND, UINT, PageBounds, std::string_view language);
    void DataChanged();
    void ViewportChanged(bool scrolling = false);
    void Wheel(float delta, float maximum);
    void SetViewport(float origin, bool moving) {
        origin_ = origin;
        expanding_ = moving;
    }
    D2D1_RECT_F SearchRect(PageBounds b) const;
    D2D1_RECT_F GuideTarget(PageBounds, GuideAnchor) const override;
    void OpenCollection(bool downloads);
    void PickForPlaylist();
    bool SearchVisible() const { return visible_ && !detail_; }
    void SetSearchFocused(bool focused) { searchFocused_ = focused; }
    const std::wstring& Query() const { return query_[mine_]; }
    void SetQuery(std::wstring text);
    void Settled();
    static constexpr UINT_PTR SettleTimer = 0x7464;
    bool Hover(PageBounds bounds, float x, float y);
    bool InPreview() const { return detail_; }
    bool DismissOverlay();
    void Cancel(HWND hwnd) override;
    void Paint(SettingsCanvas&, PageBounds, bool focused) override;
    float Bottom(PageBounds) const override;
    bool Hit(PageBounds, float x, float y) const override;
    bool Click(HWND, PageBounds, float x, float y) override;
    bool Key(HWND, PageBounds, WPARAM key, float& scroll) override;
    void ReleaseGraphics() override;
    void SetAnimationsEnabled(bool enabled) override { animate_ = enabled; }
    void SnapAnimations() override;
    bool HasAnimations(MotionValue::TimePoint now) const override;
    labels::Text Error() const override;

private:
    enum class Action { None, Library, Mine, Filter, Refresh, Import, RetryPreview, Info,
        Preview, Heart, Apply, Download, Cancel, Remove, Topic, Previous, Next, Back, RetryCover, More, Playlist };
    struct Control {
        Action action;
        D2D1_RECT_F rect;
        std::string id;
        bool InGrid() const {
            return action == Action::Preview || action == Action::Heart || action == Action::More ||
                action == Action::Playlist;
        }
    };
    struct Layout;
    void PrepareCards(const Layout&);
    std::size_t CardBudget(const Layout&) const;
    void Build() override;
    const wchar_t* Tr(labels::Text label) const { return label.For(language_); }
    const WallpaperItem* Find(const std::string& id) const;
    void ResetGrid(bool searchChanged = false);
    void SlideTo(WallpaperTopic topic);
    void FinishSlide();
    void ExtendGrid(PageBounds);
    void PaintHeader(SettingsCanvas&, const Layout&);
    void PaintTopics(SettingsCanvas&, const Layout&);
    void PaintCard(SettingsCanvas&, const WallpaperItem&, D2D1_RECT_F, float opacity);
    bool Filtered() const { return !Query().empty() || (!mine_ && topic_ != WallpaperTopic::All); }
    bool CanLoadMore() const;
    bool RequestMore();
    void PaintGrid(SettingsCanvas&, const Layout&, bool focused);
    void Preload(const Layout&, int first, int past, int end);
    void PaintDetail(SettingsCanvas&, const Layout&);
    void PreviewIcon(SettingsCanvas&, preview::Icon, float x, float y, float size, D2D1_COLOR_F, bool outline = false);
    void StartVideo(const WallpaperItem&, const Layout&);
    using Image = std::shared_ptr<const platform::windows::wallpaper::StaticImage>;
    Image PaintImage(SettingsCanvas&, const WallpaperItem&, D2D1_RECT_F, bool preview, float radius = 12.f);
    void Button(SettingsCanvas&, Action, D2D1_RECT_F, labels::Text, const std::string& id = {},
        bool primary = false, bool overlay = false);
    int At(PageBounds, float x, float y) const;
    bool Activate(Control control);
    int Choose(D2D1_RECT_F, const std::vector<std::wstring>&, int selected) const;
    WallpaperController& controller_;
    const MaterialSettings& materials_;
    float& scroll_;
    std::function<void(bool)> preview_;
    Capture capture_;
    WallpaperPlaylist& playlist_;
    std::function<bool()> confirmRemove_;
    bool picking_ = false, playlistSaveFailed_ = false;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> outgoingGrid_;
    MotionValue gridSlide_{0.f};
    float gridTop_ = 0.f, gridOffset_ = 0.f;
    HWND owner_ = nullptr;
    UINT imageReady_ = 0;
    platform::windows::wallpaper::ThumbnailLoader images_;
    std::vector<std::size_t> grid_;
    struct Tile { WallpaperTopic topic; std::size_t sample; };
    const WallpaperItem& TileCover(const Tile&) const;
    std::vector<Tile> tiles_;
    unsigned topicPagesLeft_ = 0;
    WallpaperTopic topic_ = WallpaperTopic::All;
    std::wstring query_[2];
    int firstTopic_ = 0;
    MotionValue topicSlide_, topicHighlight_;
    std::optional<D2D1_POINT_2F> pointer_;
    std::unordered_map<std::string, MotionValue> cardReveals_;
    std::shared_ptr<const platform::windows::wallpaper::StaticImage> previewFallback_;
    std::vector<Control> controls_;
    std::string previewId_, focusedId_;
    Action focus_ = Action::None;
    bool visible_ = false, parked_ = false, detail_ = false, animate_ = true;
    const bool mine_ = true; // Local collection only.
    PageBounds warmBounds_{};
    bool warming_ = false;
    bool returningToTab_ = false;
    bool openingDownloads_ = false;
    bool moving_ = false, expanding_ = false, previewImage_ = false, nextImages_ = false;
    bool searchFocused_ = false, scrolling_ = false, down_ = true;
    bool catalogFailed_ = false;
    float lastScroll_ = 0.f;
    float origin_ = 0.f;
    std::optional<bool> loadingMoreImages_;
    std::uint64_t version_ = 0;
    std::size_t shown_ = 0;
    enum class MineFilter { All, Saved, Downloaded, Local };
    MineFilter mineFilter_ = MineFilter::Downloaded;
    struct TabView {
        float scroll = 0.f;
        std::size_t shown = 0;
        bool down = true;
    };
    TabView otherTab_;
    float savedScroll_ = 0.f;
    bool restoreFocus_ = false;
    std::shared_ptr<platform::windows::MomentsPlayer> video_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> imageTarget_;
    VisibleImageCache<platform::windows::wallpaper::StaticImage,
        Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> covers_;
    std::weak_ptr<const platform::windows::WidgetBitmap> uploadedFrame_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> videoBitmap_;
    void ResetVideoBitmap() { uploadedFrame_.reset(); videoBitmap_.Reset(); }
    preview::Glass glass_;
    ScreenPicker picker_;
    std::array<Microsoft::WRL::ComPtr<ID2D1PathGeometry>, static_cast<size_t>(preview::Icon::Count)> icons_;
    std::wstring measuredTitle_, measuredResolution_;
    float titleWidth_ = 0, resolutionWidth_ = 0;
    bool info_ = false, previewFailed_ = false;
    MotionValue videoOpacity_{0.f};
    Action hoverAction_ = Action::None;
    MotionValue tab_{0.f};
};
}
