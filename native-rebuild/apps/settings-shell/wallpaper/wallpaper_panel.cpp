#include "apps/settings-shell/wallpaper/wallpaper_panel.h"
#include "apps/settings-shell/wallpaper/wallpaper_topics.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/wallpaper/screen_picker.h"
#include "platform/windows/menu_bar/menu_bar_motion.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include "platform/windows/wallpaper/thumbnail_loader.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include "apps/settings-shell/menu_bar/panel_wordmark.h"
#include <utility>

namespace lume::remake {
namespace {
using D2D1::ColorF;
using D2D1::Point2F;
using D2D1::RectF;
using labels::Text;
using Microsoft::WRL::ComPtr;
namespace wall = labels::wall;
namespace images = platform::windows::wallpaper;
namespace motion = platform::windows::menu_bar_motion;
constexpr wchar_t PanelClass[] = L"LumeWallpaperPanel";
constexpr int Width = 280, Height = 638, Tip = 10;
constexpr float Header = 106.f, TabTop = 67.f;
constexpr float Footer = 60.f;
constexpr UINT ImageReady = WM_APP + 21;
constexpr UINT_PTR Frame = 1, MaterialStart = 2;
constexpr std::size_t Batch = 30;
constexpr UINT32 Ink = 0x202023;
constexpr std::array<Text,3> Tabs{{
    {L"精选", L"精選", L"Featured"}, {L"最新", L"最新", L"Latest"}, {L"我的", L"我的", L"Mine"}
}};
constexpr unsigned TabCount = static_cast<unsigned>(Tabs.size());
constexpr float TabWidth = Width / static_cast<float>(TabCount);
constexpr float TabCenter(unsigned page) { return (page+.5f)*TabWidth; }
constexpr Text Retry{L"点击重试", L"點一下重試", L"Try again"};
constexpr Text Cancel{L"取消", L"取消", L"Cancel"};
constexpr Text PanelTitle{L"壁纸", L"桌布", L"Wallpapers"};
constexpr Text QueueFull{L"下载队列已满，请稍后再试。", L"下載佇列已滿，請稍後再試。", L"Download queue full. Try again later."};
constexpr Text TransferFailed{L"下载失败，请重试。", L"下載失敗，請重試。", L"Download failed. Try again."};
constexpr Text NoDownloads{L"还没有下载过壁纸", L"還沒有下載過桌布", L"No downloaded wallpapers yet"};
constexpr Text More{L"继续浏览", L"繼續瀏覽", L"Show more"};

bool Inside(D2D1_RECT_F r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

using panel_art::Bitmap;
using panel_art::CoverBrush;

// Keep the card image edge-to-edge without stretching non-16:9 photographs.
void DrawCover(SettingsCanvas& c, const images::StaticImage& image, D2D1_RECT_F rect) {
    const auto bitmap = Bitmap(c,image);
    if (!bitmap) return;
    const float width = rect.right - rect.left, height = rect.bottom - rect.top;
    const float factor = std::max(width / image.width, height / image.height);
    const float x = (image.width - width / factor) * .5f, y = (image.height - height / factor) * .5f;
    c.target->DrawBitmap(bitmap.Get(), rect, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
        RectF(x, y, image.width - x, image.height - y));
}
} // namespace

struct WallpaperPanel::View {
    enum class Action { None, Tab, Refresh, Select, Set, Download, Cancel, RetryImage, Next, Dismiss };
    struct Hit {
        Action action = Action::None;
        int index = -1;
        std::string id;
        bool operator==(const Hit& other) const {
            return action == other.action && index == other.index && id == other.id;
        }
    };
    using Cover = std::shared_ptr<const images::StaticImage>;
    struct Starter {
        Cover image;
        bool tried = false;

        Cover Get(unsigned index) {
            if (tried) return image;
            tried = true;
            image = panel_art::BundledCover(PanelStarterResource+index);
            return image;
        }
    };
    struct Graphics {
        SettingsCanvas canvas;
        platform::windows::LayeredSurface surface;
        ComPtr<ID2D1PathGeometry> outline;
        ComPtr<ID2D1TransformedGeometry> wordmark;
        ComPtr<ID2D1BitmapBrush> lettering, preview;
        Cover titleSource;
        ComPtr<ID2D1Bitmap> outgoingFeed;
        std::string previewId;
        platform::windows::WidgetMaterialRuntime glass;
        ScreenPicker picker;
        images::ThumbnailLoader loader;
        std::array<Starter,PanelStarterIds.size()> starters;
        std::array<unsigned,PanelStarterIds.size()> starterOrder{};
        ComPtr<ID2D1LinearGradientBrush> shade;
    };
    WallpaperPanel& owner;
    WallpaperController& controller;
    std::unique_ptr<Graphics> graphics;
    platform::windows::VBlankTicker ticker;
    HWND hwnd = nullptr, bar = nullptr;
    platform::windows::ForegroundLease foreground;
    POINT origin{};
    UINT dpi = 96;
    float height = 0, tipX = 0, offset = 0, scale = 1.f;
    bool highContrast = false, allowFrost = false, frosted = false, pickerPressed = false, removing = false;
    std::uint64_t applyingTo = 0;
    std::string language;
    bool animate = false, acquired = false, tracking = false, closing = false;
    bool spinnerVisible = false;
    bool waiting = true, more = false, indexed = false;
    unsigned tab = 0, seed = 0;
    std::size_t requested = Batch;
    std::uint64_t version = 0;
    std::vector<std::size_t> entries;
    MotionValue reveal{0.f}, slide{1.f}, scroll{0.f};
    float indicator = TabCenter(0), fromIndicator = 0.f, feedX = 0.f, fromX = 0.f;
    unsigned previousTab = 0;
    Hit pressed{}, hover{};
    int focused = -1;
    std::string selected, transfer;
    Text notice = labels::Empty;
    float mouseX = -1, mouseY = -1;

    explicit View(WallpaperPanel& panel) : owner(panel), controller(panel.controller_) {}
    const wchar_t* Tr(Text text) const { return text.For(language); }
    float Row() const { return Width * 9.f/16.f; }
    int Px(float dip) const { return static_cast<int>(std::lround(dip * dpi / 96.f)); }
    float Dip(int pixel) const { return pixel * 96.f / dpi; }
    float LocalX() const { return tipX+(mouseX-tipX)/scale; }
    float LocalY() const { return mouseY/scale; }
    float FeedBottom() const { return height - (controller.State().downloading.empty() ? 0.f : Footer); }
    D2D1_RECT_F CancelRect() const { return RectF(14,height-46,language=="en" ? 96.f : 82.f,height-14); }
    float MaxScroll() const {
        return std::max(0.f, Header + Row() * entries.size() + (more ? 58.f : 0.f) - FeedBottom());
    }
    const WallpaperItem& Item(int i) const { return controller.State().items[entries[i]]; }
    bool Queued(const std::string& id) const {
        const auto& queue = controller.State().queued;
        return std::find(queue.begin(),queue.end(),id) != queue.end();
    }
    void Invalidate() const {
        if (hwnd && graphics) InvalidateRect(hwnd,nullptr,FALSE);
    }
    void Move(MotionValue& value, float target, int duration) {
        value.Retarget(target,MotionValue::Clock::now(),MotionValue::Duration(animate ? duration : 0));
        Invalidate();
    }
    void Dismiss() {
        if (!hwnd || closing) return;
        if (GetForegroundWindow()==hwnd) foreground.Release(); else foreground.Reset();
        closing = true;
        if (!animate) DestroyWindow(hwnd);
        else Move(reveal,0.f,motion::CloseMs);
    }

    bool Open(HWND parent, RECT anchor, const std::string& locale, bool animations) {
        bar = parent;
        language = locale;
        BOOL menuMotion = TRUE;
        SystemParametersInfoW(SPI_GETMENUANIMATION,0,&menuMotion,0);
        animate = animations && menuMotion;
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&monitor)) return false;
        const auto& work = monitor.rcWork;
        const int top = std::max(work.top,anchor.bottom);
        const int available = work.bottom - top - 8;
        if (available < 120 || work.right - work.left < 160) return false;
        dpi = std::min({GetDpiForWindow(bar),static_cast<UINT>((work.right-work.left-16)*96/Width),
                        static_cast<UINT>(available*96/320)});
        if (!dpi) return false;
        const int w = Px(Width), h = std::min(Px(Height),available);
        const LONG mid = anchor.left + (anchor.right-anchor.left)/2;
        origin = {std::clamp(mid-w/2,work.left+8,work.right-w-8),top};
        height = Dip(h);
        // Keep the 13 DIP half-pointer clear of the 19 DIP corner arcs.
        tipX = std::clamp(Dip(mid-origin.x),32.f,Width-32.f);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = Procedure;
        wc.hCursor = LoadCursorW(nullptr,IDC_ARROW);
        wc.lpszClassName = PanelClass;
        if (!RegisterClassExW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        if (!CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_TOPMOST, PanelClass,Tr(PanelTitle),
                WS_POPUP,origin.x,origin.y,w,h,bar,nullptr,wc.hInstance,this)) return false;
        graphics = std::make_unique<Graphics>();
        auto& g = *graphics;
        if (!g.canvas.InitializePopup(language,owner.host_) || !g.surface.EnsureSize(w,h) ||
            FAILED(g.canvas.EnsureRenderTarget(hwnd,dpi,g.surface.Dc()))) return false;
        D2D1_POINT_2F pointer{};
        g.outline = PopoverGlass::Outline(g.canvas,RectF(0,Tip,Width,height),true,tipX,true,pointer);
        g.wordmark = panel_art::Wordmark(g.canvas,"wallpaper");
        if (!g.outline) return false;
        g.picker.onChoose = [this](const std::string& id,std::uint64_t display,bool applied) {
            controller.DismissDownloadError();
            transfer = id;
            applyingTo = display;
            removing = applied;
            if (!(applied ? controller.Stop(display) : controller.Apply(id,display))) {
                notice = wall::Failed;
                transfer.clear();
                applyingTo = 0;
            }
        };
        HIGHCONTRASTW contrast{sizeof(contrast)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0);
        BOOL compositor = FALSE;
        highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON)!=0;
        allowFrost = GetDpiForWindow(hwnd)==dpi && !highContrast && !GetSystemMetrics(SM_REMOTESESSION) &&
            platform::windows::WindowsTheme().transparency &&
            SUCCEEDED(DwmIsCompositionEnabled(&compositor)) && compositor;
        g.loader.SetCacheDirectory(owner.cache_);
        // Retain only the order between opens, so the same URLs hit the disk
        // cache after a shuffle without keeping decoded bitmaps in the tray.
        if (!owner.discoverySeed_) owner.discoverySeed_ = static_cast<unsigned>(GetTickCount64()) | PanelStarterFlag;
        seed = owner.discoverySeed_;
        g.starterOrder = PanelStarterOrder(seed);
        RequestFeed();
        Move(reveal,1.f,motion::OpenMs);
        if (!Render() || !hwnd) return false;
        foreground.RecordForeground(hwnd);
        ShowWindow(hwnd,SW_SHOW);
        foreground.Activate();
        return hwnd != nullptr;
    }
    void Release() {
        ticker.Stop();
        if (hwnd) { KillTimer(hwnd,Frame); KillTimer(hwnd,MaterialStart); }
        graphics.reset();
        std::vector<std::size_t>().swap(entries);
        if (acquired) controller.ClosePanel();
        acquired = false;
    }
    void RequestFeed() {
        waiting = true;
        if (acquired) controller.SetPanelFeed(tab,seed,requested);
        else waiting = acquired = controller.OpenPanel(tab,seed,requested);
    }
    void FinishSlide() {
        graphics->outgoingFeed.Reset();
        slide.Snap(1.f);
        feedX = 0.f;
        indicator = TabCenter(tab);
    }
    ComPtr<ID2D1Bitmap> CaptureFeed() {
        // Capture the visible page, including any unfinished slide. The
        // glass, rounded clip, popup scale and fixed actions belong to the host.
        auto& g = *graphics;
        auto& c = g.canvas;
        ComPtr<ID2D1BitmapRenderTarget> layer;
        if (FAILED(c.target->CreateCompatibleRenderTarget(D2D1::SizeF(Width,height-Header),&layer))) return {};
        auto target = std::move(c.target);
        c.target = layer;
        layer->BeginDraw();
        layer->Clear(ColorF(0u,0.f));
        layer->SetTransform(D2D1::Matrix3x2F::Translation(0,-Header));
        PaintCards(true);
        c.target = std::move(target);
        ComPtr<ID2D1Bitmap> bitmap;
        if (FAILED(layer->EndDraw()) || FAILED(layer->GetBitmap(&bitmap))) return {};
        return bitmap;
    }
    void TransitionTo(unsigned next) {
        // Reversing before the previous page has left only travels back
        // to the visible seam. A third tab enters from the full width.
        auto& outgoing = graphics->outgoingFeed;
        const float start = outgoing && next == previousTab ?
            feedX-std::copysign(static_cast<float>(Width),fromX) : next > tab ? Width : -Width;
        outgoing = animate && start != 0.f ? CaptureFeed() : nullptr;
        previousTab = tab;
        tab = next;
        if (outgoing) {
            fromX = feedX = start;
            fromIndicator = indicator;
            slide.Snap(0.f);
            slide.Retarget(1.f,MotionValue::Clock::now(),MotionValue::Duration(270));
        } else FinishSlide();
    }
    void Switch(unsigned next, bool refresh = false) {
        if (!refresh && next == tab) return;
        if (next != tab) TransitionTo(next);
        selected.clear();
        graphics->picker.Reset();
        focused = -1;
        hover = pressed = {};
        requested = Batch;
        entries.clear();
        more = false;
        notice = labels::Empty;
        scroll.Snap(0.f);
        if (!tab) seed = owner.discoverySeed_;
        if (refresh) {
            seed = std::max(1u,(seed+1u) & ~PanelStarterFlag);
            if (!tab) owner.discoverySeed_ = seed;
            graphics->loader.RetryFailed();
            if(acquired) {
                if(!tab)controller.EnsureFeatured(true);
                else if(tab==1&&!controller.State().loading)controller.Refresh(true);
            }
        }
        RequestFeed();
        Invalidate();
    }
    void NextPage() {
        if (!more || waiting || controller.State().loading) return;
        if (indexed) {
            requested += Batch;
            RequestFeed();
        } else if (controller.LoadMore(true)) waiting = true;
        Invalidate();
    }
    void ScrollTo(float destination) {
        if (graphics->picker.Open()) {
            graphics->picker.Close(animate);
            Invalidate();
            return;
        }
        focused = -1;
        Move(scroll,std::clamp(destination,0.f,MaxScroll()),135);
        if (destination >= MaxScroll()-Row() && !entries.empty()) NextPage();
    }

    void Sync() {
        const auto& s = controller.State();
        if (scroll.Target() > MaxScroll()) scroll.Snap(MaxScroll());
        if (!transfer.empty()) {
            const auto screen = std::find_if(s.displays.begin(),s.displays.end(),[&](const auto& display) {
                return display.id == applyingTo;
            });
            const auto saved = std::find_if(s.items.begin(),s.items.end(),[&](const auto& item) {
                return item.id == transfer && item.downloaded;
            });
            if (applyingTo && (screen == s.displays.end() || !screen->error.empty())) {
                notice = screen == s.displays.end() ? wall::DisplayMissing : wall::Failed;
                transfer.clear();
            } else if (applyingTo ? ScreenPicker::Applied(*screen,transfer) != removing : saved != s.items.end()) {
                transfer.clear();
                notice = labels::Empty;
            } else if (!s.error.empty() && s.error != "WALLPAPER_CANCELLED" && s.error != "cancelled" &&
                       s.downloading != transfer && !Queued(transfer)) {
                if (s.error == "WALLPAPER_DOWNLOAD_QUOTA") notice = wall::Quota;
                else if (s.error == "WALLPAPER_VIP_QUOTA") notice = wall::VipQuota;
                else if (s.error == "WALLPAPER_DOWNLOAD_QUEUE_FULL") notice = QueueFull;
                else if (s.error == "WALLPAPER_DOWNLOAD_AUTHORIZATION" || s.error == "WALLPAPER_AUTH_REQUIRED")
                    notice = wall::Auth;
                else if (s.error == "WALLPAPER_DISPLAY_MISSING") notice = wall::DisplayMissing;
                else notice = wall::DownloadFailure(s.error, applyingTo ? wall::Failed : TransferFailed);
                transfer.clear();
            }
            if (transfer.empty()) applyingTo = 0;
        }
        // All indices refer to this exact publication. While switching feeds
        // discard stale observations, including results for the previous tab.
        if (tab!=2&&(s.panelTab != tab || s.panelSeed != seed)) {
            if (s.itemsVersion != version) {
                entries.clear();
                version = s.itemsVersion;
                waiting = true;
            }
            Invalidate();
            return;
        }
        if (s.itemsVersion != version || waiting || indexed != s.panelIndexed) {
            version = s.itemsVersion;
            indexed = s.panelIndexed;
            entries.clear();
            for (std::size_t i = 0; i < s.items.size(); ++i) {
                const auto& item = s.items[i];
                if(tab==2) {
                    if(item.downloaded&&!item.missing)entries.push_back(i);
                    continue;
                }
                if (!item.official) continue;
                if(!tab) {
                    if(item.featuredRank)entries.push_back(i);
                    continue;
                }
                if(item.video)continue;
                if (indexed) {
                    if (item.panelRank) entries.push_back(i);
                    continue;
                }
                if (!item.inCatalog || item.topicOnly) continue;
                if (tab == 1) entries.push_back(i);
            }
            if(!tab) {
                std::stable_sort(entries.begin(),entries.end(),[&](auto i,auto j) {
                    return s.items[i].featuredRank<s.items[j].featuredRank;
                });
            } else if (indexed || tab == 1) {
                std::stable_sort(entries.begin(),entries.end(),[&](auto i, auto j) {
                    return indexed ? s.items[i].panelRank < s.items[j].panelRank :
                                     s.items[i].createdAt > s.items[j].createdAt;
                });
            }
            more = tab!=1?false:indexed ? s.panelMore : s.moreImages;
            if (scroll.Target() > MaxScroll()) scroll.Snap(MaxScroll());
            if (focused >= static_cast<int>(entries.size())) focused = -1;
            if (graphics->picker.Open() && std::none_of(entries.begin(),entries.end(),[&](auto i) {
                    return s.items[i].id == graphics->picker.Item();
                })) graphics->picker.Reset();
        }
        waiting = tab==2?false:!tab?(!s.hasFeatured&&(s.featuredLoading||s.featuredError.empty())):
            !s.hasImages && (s.loading || (s.catalogError.empty() && s.status != "failed"));
        Invalidate();
    }

    D2D1_RECT_F Card(int i) const {
        const float top = Header + i * Row() - offset;
        return RectF(0,top,Width,top+Row());
    }
    D2D1_RECT_F Button(float bottom) const {
        return RectF(Width-(language=="en" ? 148.f : 110.f),bottom-40,Width-12,bottom-10);
    }
    static bool CanDownload(const WallpaperItem& item) {
        return item.official && !item.downloaded;
    }
    Cover StarterCover(unsigned rank) const {
        if (tab || !(seed & PanelStarterFlag) || rank >= PanelStarterIds.size()) return {};
        const auto index = graphics->starterOrder[rank];
        return graphics->starters[index].Get(index);
    }
    Cover BundledCover(const WallpaperItem& item) const {
        // A changed manifest, a fallback listing or a different ID at this
        // position must always use the actual thumbnail from the controller.
        if (tab || !(seed & PanelStarterFlag) || !indexed || !item.official || item.video ||
            !item.panelRank || item.panelRank > PanelStarterIds.size()) return {};
        const auto rank = item.panelRank-1;
        if (item.id != PanelStarterIds[graphics->starterOrder[rank]]) return {};
        return StarterCover(rank);
    }
    Cover CurrentCover(const WallpaperItem& item) const {
        if (auto image = BundledCover(item)) return image;
        return graphics->loader.Peek(item.thumbnail);
    }
    Cover LoadCover(const WallpaperItem& item, int w, int h) {
        if (auto image = BundledCover(item)) return image;
        return graphics->loader.Get(item.thumbnail,w,h);
    }
    bool CanSet(const WallpaperItem& item) const {
        const auto& s = controller.State();
        return !s.displays.empty() && s.downloading != item.id && !Queued(item.id) &&
            (item.downloaded || item.official) && (!item.missing || item.official);
    }
    bool HasNotice() const { return *notice.simplified != 0; }
    Hit At(float x, float y) const {
        if (closing || !graphics->picker.Item().empty() || x < 0 || x >= Width || y < TabTop || y >= height) return {};
        if (y < Header) return {Action::Tab,static_cast<int>(x/TabWidth)};
        const auto& active = controller.State().downloading;
        if (!active.empty() && y >= FeedBottom())
            return Inside(CancelRect(),x,y) ? Hit{Action::Cancel,-1,active} : Hit{};
        if (active.empty() && std::hypot(x-25,y-height+25) < 18.f) return {Action::Refresh};
        if (HasNotice() && y < Header+58) return {Action::Dismiss};
        // Only the incoming page has live actions; the old one is a bitmap.
        x -= feedX;
        if (x < 0.f || x >= Width) return {};
        if (entries.empty() && !waiting)
            return {more ? Action::Next : Action::Refresh};
        const int i = static_cast<int>((y-Header+offset)/Row());
        if (i >= static_cast<int>(entries.size())) return more ? Hit{Action::Next} : Hit{};
        const auto& item = Item(i);
        if (active == item.id) return {};
        const auto action = Button(Card(i).bottom);
        if (Inside(action,x,y)) {
            if (Queued(item.id)) return {Action::Cancel,i,item.id};
            if (CanSet(item)) return {Action::Set,i,item.id};
            return {};
        }
        if (graphics->loader.Failed(item.thumbnail,Px(Width),Px(Row())))
            return {Action::RetryImage,i,item.id};
        return {Action::Select,i,item.id};
    }

    void Activate(const Hit& hit) {
        if (hit.index >= 0 && !hit.id.empty() &&
            (hit.index >= static_cast<int>(entries.size()) || hit.id != Item(hit.index).id)) return;
        notice = labels::Empty;
        switch (hit.action) {
        case Action::Tab: Switch(static_cast<unsigned>(hit.index)); break;
        case Action::Set:
            if (!CanSet(Item(hit.index))) break;
            FinishSlide();
            selected = hit.id;
            scroll.Snap(offset);
            if (const auto& displays = controller.State().displays;
                displays.size()==1 && ScreenPicker::Applied(displays.front(),hit.id))
                graphics->picker.onChoose(hit.id,displays.front().id,true);
            else graphics->picker.Show(hit.id,Button(Card(hit.index).bottom),focused==hit.index,animate);
            break;
        case Action::Refresh: Switch(tab,true); break;
        case Action::Next: NextPage(); break;
        case Action::RetryImage: graphics->loader.RetryFailed(Item(hit.index).thumbnail); break;
        case Action::Select:
            selected = selected == hit.id ? std::string{} : hit.id;
            break;
        case Action::Download:
            selected = transfer = hit.id;
            applyingTo = 0;
            controller.DismissDownloadError();
            if (!controller.Download(hit.id)) {
                notice = TransferFailed;
                transfer.clear();
            }
            break;
        case Action::Cancel:
            if (hit.id != controller.State().downloading && !Queued(hit.id)) break;
            if (transfer == hit.id) transfer.clear();
            if (!controller.Cancel(hit.id)) notice = TransferFailed;
            break;
        default: break;
        }
        Invalidate();
    }
    void Key(WPARAM key) {
        if (graphics->picker.Open()) {
            graphics->picker.Key(key,controller,animate);
            Invalidate();
            return;
        }
        if (key == VK_LEFT || key == VK_RIGHT) {
            Switch((tab + (key == VK_RIGHT ? 1u : TabCount-1)) % TabCount);
            return;
        }
        if (key == VK_ESCAPE) { Dismiss(); return; }
        if (key == VK_F5) { Switch(tab,true); return; }
        if (key == VK_HOME || key == VK_END) { ScrollTo(key==VK_HOME ? 0.f : MaxScroll()); return; }
        if (key == VK_PRIOR || key == VK_NEXT) {
            ScrollTo(scroll.Target()+(key == VK_NEXT ? 1 : -1)*(FeedBottom()-Header)); return;
        }
        if (entries.empty()) {
            if (key == VK_RETURN && !waiting) Activate({more ? Action::Next : Action::Refresh});
            return;
        }
        if (key == VK_UP || key == VK_DOWN) {
            const int start = static_cast<int>(std::ceil(scroll.Target()/Row()));
            const int i = std::clamp(focused < 0 ? start : focused + (key == VK_DOWN ? 1 : -1),
                                     0,static_cast<int>(entries.size())-1);
            const float top = Row()*i;
            const float bottom = top+Row()-(FeedBottom()-Header);
            ScrollTo(std::max(bottom,std::min(top,scroll.Target())));
            focused = i;
            selected = Item(i).id;
            return;
        }
        if ((key == VK_RETURN || key == VK_SPACE) && focused >= 0) {
            const auto& item = Item(focused);
            if (controller.State().downloading == item.id || Queued(item.id))
                Activate({Action::Cancel,focused,item.id});
            else if (key==VK_SPACE && CanDownload(item))
                Activate({Action::Download,focused,item.id});
            else if (CanSet(item)) Activate({Action::Set,focused,item.id});
        }
    }

    void Line(float x, float y, float x2, float y2, float thickness = 1.5f) {
        auto& c = graphics->canvas;
        c.target->DrawLine({x,y},{x2,y2},c.brush.Get(),thickness);
    }
    void HeaderArt() {
        auto& c = graphics->canvas;
        const ColorF white(0xffffff);
        auto& g = *graphics;
        c.FillRect(0,0,Width,height,ColorF(Ink,frosted ? .29f : 1.f));
        if (g.wordmark) {
            if (!highContrast) {
                const auto first = entries.empty() ? StarterCover(0) : CurrentCover(Item(0));
                if(first) owner.titleCover_=first;
                const auto cover=owner.TitleCover();
                if(cover!=g.titleSource) {
                    g.titleSource=cover;
                    g.lettering=cover?CoverBrush(c,*cover,RectF(15,22,203,62)):nullptr;
                }
            }
            panel_art::Paint(c,g.wordmark.Get(),highContrast?nullptr:g.lettering.Get(),false);
        } else {
            c.Text(L"wallpaper",c.hero.Get(),16,18,Width-16,TabTop,white);
        }
        for (unsigned i = 0; i < Tabs.size(); ++i) {
            const bool over = hover.action == Action::Tab && hover.index == static_cast<int>(i);
            c.Text(Tr(Tabs[i]),c.centered.Get(),i*TabWidth,TabTop,(i+1)*TabWidth,Header-4,
                ColorF(0xffffff,tab==i ? 1.f : over ? .92f : .72f));
        }
        c.FillRoundRect(indicator-11,Header-9,indicator+11,Header-6.5f,1.25f,white);
    }

    void PaintSpinner(float y) {
        if (y+17.f <= Header || y-17.f >= FeedBottom()) return;
        spinnerVisible = true;
        auto& c = graphics->canvas;
        D2D1_MATRIX_3X2_F saved;
        c.target->GetTransform(&saved);
        const int phase = animate ? static_cast<int>((GetTickCount64()/90)%8) : 0;
        for (int i=0; i<8; ++i) {
            c.target->SetTransform(D2D1::Matrix3x2F::Rotation(45.f*(phase-i),Point2F(Width*.5f,y))*saved);
            c.FillRoundRect(Width*.5f-3.f,y-17.f,Width*.5f+3.f,y-5.5f,3.f,ColorF(0u,.38f));
            c.FillRoundRect(Width*.5f-2.f,y-16.f,Width*.5f+2.f,y-6.5f,2.f,ColorF(0xffffff,1.f-.10f*i));
        }
        c.target->SetTransform(saved);
    }
    void PaintRow(int index, bool snapshot) {
        auto& g = *graphics;
        auto& c = g.canvas;
        const auto& item = Item(index);
        const auto r = Card(index);
        const auto& s = controller.State();
        const bool active = s.downloading == item.id;
        const bool queued = Queued(item.id);
        const bool over = hover.id == item.id;
        const bool detail = over || (hover.id.empty() && (selected == item.id || focused == index)) || queued;
        const bool buttonOver = over && (hover.action == Action::Set || hover.action == Action::Cancel);
        const int w = Px(Width), h = Px(Row());
        const auto image = snapshot ? CurrentCover(item) : LoadCover(item,w,h);
        if (image) {
            DrawCover(c,*image,r);
        } else {
            c.FillRect(0,r.top,Width,r.bottom,ColorF(index%2 ? 0x303135 : 0x2a2b2f,frosted ? .12f : 1.f));
            const auto text = g.loader.Failed(item.thumbnail,w,h) ? wall::RetryCover : wall::Loading;
            if (!active) c.Text(Tr(text),c.centered.Get(),14,r.top,Width-14,r.bottom,ColorF(0xc7c7cb));
        }
        if (active) {
            PaintSpinner((r.top+r.bottom)*.5f);
            return;
        }
        const auto y = r.bottom-25.f;
        const auto white = ColorF(0xffffff);
        if (detail) {
            if (!g.shade) {
                const D2D1_GRADIENT_STOP stops[]{{0.f,ColorF(0u,0.f)},{1.f,ColorF(0u,.68f)}};
                ComPtr<ID2D1GradientStopCollection> colors;
                if (SUCCEEDED(c.target->CreateGradientStopCollection(stops,2,&colors)))
                    c.target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},{0,82}),
                        colors.Get(),&g.shade);
            }
            if (g.shade) {
                g.shade->SetTransform(D2D1::Matrix3x2F::Translation(0,r.bottom-82));
                c.target->FillRectangle(RectF(0,r.bottom-82,Width,r.bottom),g.shade.Get());
            }
            const auto button = Button(r.bottom);
            const float left = y >= height-58 ? 58.f : 17.f;
            const bool applied = std::any_of(s.displays.begin(),s.displays.end(),[&](const auto& screen) {
                return ScreenPicker::Applied(screen,item.id);
            });
            c.Text(item.title.c_str(),c.semibold.Get(),left,y-17,button.left-8,y+17,white);
            const auto action = queued ? wall::CancelQueue : applied ? wall::Unapply :
                item.downloaded ? wall::ApplyNow : wall::DownloadApply;
            const auto fill = applied ? ColorF(0x551A1D,buttonOver ? .98f : .85f) :
                ColorF(0xffffff,buttonOver ? 1.f : queued || CanSet(item) ? .93f : .55f);
            c.FillRoundRect(button.left,button.top,button.right,button.bottom,15,fill);
            c.Text(Tr(action),c.centered.Get(),button.left,button.top,button.right,button.bottom,
                applied ? ColorF(0xFFCECA) : ColorF(Ink));
        }
    }
    void PaintTransfer(const WallpaperState& s) {
        auto& g = *graphics;
        auto& c = g.canvas;
        const auto white = ColorF(0xffffff);
        const float y = height-Footer*.5f;
        const auto button = CancelRect();
        c.FillRect(0,height-Footer,Width,height,ColorF(Ink,frosted ? .66f : 1.f));
        c.FillRoundRect(button.left,button.top,button.right,button.bottom,8.f,
            ColorF(0u,hover.action==Action::Cancel && hover.id==s.downloading ? .92f : .78f));
        c.FillRoundRect(25,y-5,27.8f,y+5,1.f,white);
        c.FillRoundRect(30,y-5,32.8f,y+5,1.f,white);
        c.Text(Tr(Cancel),c.centered.Get(),36,button.top,button.right-4,button.bottom,white);
        // A different tab may omit the running item. Keep only its thumbnail
        // for this transfer, independent of the scrolling viewport's cache.
        const auto rect = RectF(201,y-18,265,y+18);
        if (!g.preview) {
            const auto it = std::find_if(s.items.begin(),s.items.end(),
                [&](const auto& item){ return item.id == s.downloading; });
            Cover image = it != s.items.end() ? CurrentCover(*it) : nullptr;
            if (!image && !s.downloadThumbnail.empty())
                image = g.loader.Get(s.downloadThumbnail,Px(64),Px(36));
            if (image) g.preview = CoverBrush(c,*image,rect);
        }
        if (g.preview) {
            c.target->FillRoundedRectangle(D2D1::RoundedRect(rect,5.f,5.f),g.preview.Get());
            c.DrawRoundRect(201,y-18,265,y+18,5.f,ColorF(0xffffff,.35f),.8f);
        } else {
            c.Text(Tr(wall::Loading),c.noteCentered.Get(),116,y-18,265,y+18,white);
        }
        c.FillRect(0,height-3,Width,height,ColorF(0xffffff,.12f));
        if (s.total) {
            const auto progress = std::min(1.f,static_cast<float>(s.received)/s.total);
            c.FillRect(0,height-3,Width*progress,height,ColorF(0x00efda));
        }
    }
    int PaintCards(bool snapshot) {
        auto& c = graphics->canvas;
        auto& loader = graphics->loader;
        const auto& s = controller.State();
        D2D1_MATRIX_3X2_F transform;
        c.target->GetTransform(&transform);
        if (graphics->outgoingFeed) {
            const float x = feedX - fromX;
            c.target->DrawBitmap(graphics->outgoingFeed.Get(),RectF(x,Header,x+Width,height));
            c.target->SetTransform(D2D1::Matrix3x2F::Translation(feedX,0)*transform);
        }
        const int first = static_cast<int>(offset/Row());
        const int end = std::min(static_cast<int>(entries.size()),
            static_cast<int>(std::ceil((offset+FeedBottom()-Header)/Row())));
        for (int i=first; i<end; ++i) PaintRow(i,snapshot);
        if (!snapshot && s.downloading.empty() && end < static_cast<int>(entries.size()) && !BundledCover(Item(end)))
            loader.Preload(Item(end).thumbnail,Px(Width),Px(Row()),true);
        if (entries.empty()) {
            const bool loading = tab==2?false:!tab?waiting:(waiting||s.loading);
            const bool failed = tab!=2&&(!acquired || (!tab?!s.featuredError.empty():!s.catalogError.empty()||s.status=="failed"));
            const float center = (Header+FeedBottom())*.5f;
            const auto message = loading ? wall::Loading : failed ? wall::CatalogFailed :
                more ? wall::NoMatches : tab == 2 ? NoDownloads : wall::NoMatches;
            c.Text(Tr(message),c.noteCentered.Get(),20,center-48,Width-20,center,ColorF(0xccccd2));
            if (!loading&&tab!=2) c.Text(Tr(more ? More : Retry),c.centered.Get(),20,center,Width-20,center+42,ColorF(0xffffff));
        } else if (!entries.empty() && more) {
            const auto y = Card(static_cast<int>(entries.size())).top;
            const auto text = waiting || s.loading ? wall::Loading : s.catalogError.empty() ? More : Retry;
            c.Text(Tr(text),c.centered.Get(),60,y,Width-60,y+58,ColorF(0xccccd2));
        }
        c.target->SetTransform(transform);
        return std::max(1,end-first);
    }
    void PaintFeed() {
        auto& c = graphics->canvas;
        auto& loader = graphics->loader;
        const auto& s = controller.State();
        if (graphics->previewId != s.downloading) {
            graphics->previewId = s.downloading;
            graphics->preview.Reset();
        }
        spinnerVisible = false;
        c.target->PushAxisAlignedClip(RectF(0,Header,Width,FeedBottom()),D2D1_ANTIALIAS_MODE_ALIASED);
        loader.BeginFrame(hwnd,ImageReady);
        const auto visible = PaintCards(false);
        if (HasNotice()) {
            c.FillRoundRect(11,Header+8,Width-11,Header+54,13,ColorF(0x17171a,.96f));
            c.Text(Tr(notice),c.noteCentered.Get(),19,Header+8,Width-42,Header+54,ColorF(0xffffff));
            c.SetBrush(ColorF(0xccccd2));
            Line(Width-34,Header+27,Width-26,Header+35);
            Line(Width-34,Header+35,Width-26,Header+27);
        }
        c.target->PopAxisAlignedClip();
        if (!s.downloading.empty()) PaintTransfer(s);
        loader.EndFrame(static_cast<std::size_t>(Px(Width))*Px(Row())*visible, !s.downloading.empty());
        if (!s.downloading.empty()) return;
        const float y = height - 25;
        c.FillEllipse(25,y,16,16,ColorF(0x141417,hover.action==Action::Refresh ? .96f : .73f));
        D2D1_MATRIX_3X2_F transform;
        c.target->GetTransform(&transform);
        c.target->SetTransform(D2D1::Matrix3x2F::Scale(1.38f,1.38f,Point2F(25,y))*transform);
        c.DrawResetIcon(25,y,ColorF(0xffffff));
        c.target->SetTransform(transform);
    }
    void DisableFrost() {
        allowFrost = frosted = false;
        KillTimer(hwnd,MaterialStart);
        graphics->glass.Detach();
    }
    void CheckFrost(bool expired) {
        if (!allowFrost) return;
        const auto status = graphics->glass.Status();
        const bool ready = status.frameReady && status.frames;
        if (status.failed || (expired && !ready)) {
            DisableFrost();
            Invalidate();
        } else if (ready && !frosted) {
            KillTimer(hwnd,MaterialStart);
            frosted = true;
            Invalidate();
        }
    }
    void UpdateFrost(float opacity) {
        using namespace platform::windows;
        if (!allowFrost) return;
        auto& glass = graphics->glass;
        IceMaterialParameters p{};
        p.size = sizeof(p);
        p.owner = hwnd;
        p.frosted = p.lightForeground = 1;
        p.opticalProfile = 7;
        p.popoverTip = tipX / Width;
        p.studioScope = glass_scope::Dock;
        p.cornerRadius = 19.f*scale;
        p.opacityEnabled = p.lensOverride = 1;
        p.opacity = opacity;
        p.lensX = tipX*(1.f-scale);
        p.lensWidth = Width*scale;
        p.lensHeight = height*scale;
        p.contactX = -.62f;
        p.contactY = -.85f;
        p.reducedMotion = !animate;
        if (glass.State()==WidgetMaterialState::Detached) {
            if (!glass.Attach(p) || !SetTimer(hwnd,MaterialStart,1200,nullptr)) DisableFrost();
        } else if (!glass.Update(p)) DisableFrost();
    }
    void PaintPicker() {
        auto& g = *graphics;
        if (g.picker.Item().empty()) return;
        preview::Frame image{};
        const auto& state = controller.State();
        for (const auto index : entries) {
            const auto& item = state.items[index];
            if (item.id != g.picker.Item()) continue;
            if (const auto cover = CurrentCover(item))
                image = {cover->pixels.data(),cover->width,cover->height,cover};
            break;
        }
        g.picker.Paint(g.canvas,image,RectF(0,0,Width,height),state,language);
    }
    bool Render() {
        if (!graphics || !hwnd) return false;
        const auto now = MotionValue::Clock::now();
        const float amount = reveal.Value(now);
        if (closing && amount <= 0.f) { DestroyWindow(hwnd); return true; }
        auto& g = *graphics;
        auto& c = g.canvas;
        if (!c.target) return false;
        const auto frame = motion::Sample(amount);
        scale = frame.scale;
        offset = scroll.Value(now);
        if (g.outgoingFeed) {
            const float remaining = 1.f-slide.Value(now);
            feedX = fromX*remaining;
            const float destination = TabCenter(tab);
            indicator = destination+(fromIndicator-destination)*remaining;
            if (!slide.Active(now)) FinishSlide();
        }
        hover = At(LocalX(),LocalY());
        UpdateFrost(frame.opacity);
        c.target->BeginDraw();
        c.target->Clear(ColorF(0u,0.f));
        c.target->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale,Point2F(tipX,0)));
        c.target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),g.outline.Get()),nullptr);
        HeaderArt();
        PaintFeed();
        PaintPicker();
        c.target->PopLayer();
        c.SetBrush(ColorF(0xffffff,.12f));
        c.target->DrawGeometry(g.outline.Get(),c.brush.Get(),1.f);
        c.target->SetTransform(D2D1::Matrix3x2F::Identity());
        if (FAILED(c.target->EndDraw())) return false;
        if (!g.surface.PresentFrame(hwnd,&origin,static_cast<BYTE>(std::lround(255.f*frame.opacity)))) return false;
        const bool moving = reveal.Active(now) || slide.Active(now) || scroll.Active(now) || g.picker.Moving(now);
        if (moving) {
            KillTimer(hwnd,Frame);
            ticker.Run(hwnd,[this]{Invalidate();});
        } else {
            ticker.Pause();
            if (animate && spinnerVisible) SetTimer(hwnd,Frame,90,nullptr);
            else KillTimer(hwnd,Frame);
        }
        return true;
    }

    static LRESULT CALLBACK Procedure(HWND window, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<View*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->hwnd = window;
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window,msg,w,l);
        if (msg == WM_NCDESTROY) {
            SetWindowLongPtrW(window,GWLP_USERDATA,0);
            self->Release();
            self->hwnd = nullptr;
        }
        if (!self->graphics) return DefWindowProcW(window,msg,w,l);
        // The session swaps its UI snapshot before the posted data-change
        // message. Input and paint already in the queue must not use old rows.
        if (self->acquired && self->version != self->controller.State().itemsVersion)
            self->Sync();
        const auto pointer = [&] {
            self->mouseX = self->Dip(GET_X_LPARAM(l));
            self->mouseY = self->Dip(GET_Y_LPARAM(l));
            return self->At(self->LocalX(),self->LocalY());
        };
        auto& picker = self->graphics->picker;
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(window,&paint);
            EndPaint(window,&paint);
            if (!self->Render() && self->hwnd) { self->foreground.Release(); DestroyWindow(window); }
            return 0;
        }
        case WM_PRINTCLIENT: {
            auto& surface = self->graphics->surface;
            if (w && surface.Dc()) BitBlt(reinterpret_cast<HDC>(w),0,0,surface.Width(),surface.Height(),
                surface.Dc(),0,0,SRCCOPY);
            return 0;
        }
        case WM_TIMER:
            if (w == Frame) self->Invalidate();
            else if (w == MaterialStart) self->CheckFrost(true);
            return 0;
        case IceMaterialStatusChangedMessage: self->CheckFrost(false); return 0;
        case ImageReady: self->Invalidate(); return 0;
        case WM_ACTIVATE:
            if (LOWORD(w)==WA_INACTIVE) self->Dismiss();
            return 0;
        case WM_DPICHANGED: case WM_DISPLAYCHANGE: case WM_CLOSE: case WM_CANCELMODE: case WM_SETTINGCHANGE:
            self->foreground.Release();
            DestroyWindow(window);
            return 0;
        case WM_KEYDOWN:
            if (!self->closing && (!(l & (1L<<30)) || (w >= VK_PRIOR && w <= VK_DOWN))) self->Key(w);
            return 0;
        case WM_MOUSEWHEEL:
            if (!self->closing) self->ScrollTo(self->scroll.Target()-GET_WHEEL_DELTA_WPARAM(w)*96.f/WHEEL_DELTA);
            return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,window,0};
            if (!self->tracking) self->tracking = TrackMouseEvent(&event)!=FALSE;
            const auto hit = pointer();
            if (picker.Open() && picker.Hover(self->LocalX(),self->LocalY())) self->Invalidate();
            if (!(self->hover==hit)) self->Invalidate();
            SetCursor(LoadCursorW(nullptr,hit.action==Action::None ? IDC_ARROW : IDC_HAND));
            return 0;
        }
        case WM_MOUSELEAVE:
            self->tracking = false;
            self->mouseX = self->mouseY = -1;
            self->pressed = {};
            self->pickerPressed = false;
            if (picker.Open()) picker.Hover(-1,-1);
            self->Invalidate();
            return 0;
        case WM_LBUTTONDOWN: {
            const auto previous = self->hover;
            auto hit = pointer();
            self->pickerPressed = picker.Open();
            if (self->pickerPressed || self->closing) {
                self->pressed = {};
                return 0;
            }
            // A first touch can land where the hover action will appear.
            // Never spend download quota until the action has been shown.
            if (!hit.id.empty() && hit.id != self->selected && hit.id != previous.id &&
                hit.action == Action::Set)
                hit.action = Action::Select;
            self->focused = -1;
            self->pressed = std::move(hit);
            return 0;
        }
        case WM_LBUTTONUP: {
            auto hit = pointer();
            const auto pressed = std::exchange(self->pressed,Hit{});
            if (std::exchange(self->pickerPressed,false)) {
                if (!self->closing && picker.Open()) {
                    picker.Click(self->LocalX(),self->LocalY(),self->controller,self->animate);
                    self->Invalidate();
                }
                return 0;
            }
            if (pressed.action == Action::Select && hit.action == Action::Set)
                hit.action = Action::Select;
            if (hit.action != Action::None && hit == pressed) self->Activate(hit);
            return 0;
        }
        }
        return DefWindowProcW(window,msg,w,l);
    }
};

WallpaperPanel::WallpaperPanel(WallpaperController& controller) : controller_(controller) {}
WallpaperPanel::~WallpaperPanel() { Close(); }
HWND WallpaperPanel::Handle() const { return view_ ? view_->hwnd : nullptr; }
std::shared_ptr<const images::StaticImage> WallpaperPanel::TitleCover() {
    if(!discoverySeed_) discoverySeed_=static_cast<unsigned>(GetTickCount64())|PanelStarterFlag;
    if(!titleCover_) titleCover_=panel_art::BundledCover(PanelStarterResource+PanelStarterOrder(discoverySeed_)[0]);
    return titleCover_;
}
void WallpaperPanel::Configure(const std::string& cache, const SettingsCanvas* host) {
    cache_ = cache;
    host_ = host;
}
void WallpaperPanel::Toggle(HWND bar, RECT anchor, const std::string& language, bool animations) {
    if (Handle() && view_->bar == bar) {
        if (view_->closing) {
            view_->closing = false;
            view_->Move(view_->reveal,1.f,motion::OpenMs);
            view_->foreground.RecordForeground(Handle());
            view_->foreground.Activate();
        } else view_->Dismiss();
        return;
    }
    Close();
    view_ = std::make_unique<View>(*this);
    if (!view_->Open(bar,anchor,language,animations)) Close();
}
void WallpaperPanel::Close() {
    if (view_) view_->foreground.Release();
    if (Handle()) DestroyWindow(Handle());
    view_.reset();
}
void WallpaperPanel::DataChanged() {
    if (Handle() && view_->graphics && view_->acquired) view_->Sync();
}
} // namespace lume::remake
