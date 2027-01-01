#pragma once
#include "platform/windows/dynamic_island/island_window.h"
#include "platform/windows/dynamic_island/compact_widgets.h"
#include "platform/windows/dynamic_island/island_clock_card.h"
#include "platform/windows/dynamic_island/island_desktop_cards.h"
#include "platform/windows/dynamic_island/island_almanac_card.h"
#include "platform/windows/performance/performance_view.h"
#include "platform/windows/dynamic_island/notification_icon.h"
#include "platform/windows/dynamic_island/notification_display_policy.h"
#include "platform/windows/dynamic_island/island_tools_data.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/organizer/organizer_icon_client.h"
#include "platform/windows/organizer/organizer_drop_target.h"
#include "platform/windows/organizer/shell_drag.h"
#include "platform/windows/organizer/organizer_motion.h"
#include "core/organizer/organizer_interaction.h"
#include "vendor/nlohmann/json.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include "core/dynamic_island/island_shape.h"
#include "platform/windows/dynamic_island/island_shape_mask.h"
#include "core/calendar/calendar_date.h"
#include "core/calendar/lunar_calendar.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "platform/windows/text_util.h"
#include "platform/windows/performance/performance_monitor.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/lume_resource.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/widget_ui/media_timeline_labels.h"
#include "platform/windows/widget_ui/vinyl_record.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/text_fit.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/widget_ui/IceWidgetMenu.h"
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/widget_material_runtime.h"
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <utility>
#include <filesystem>
#include <fstream>

// Internal definition shared by island_window.cpp and island_window_pages.cpp.
namespace lume::platform::windows {
constexpr auto ClassName = lume::window_ids::IslandClass;
constexpr UINT_PTR TickTimer = 1, AnimationTimer = 2, HoverTimer = 3, CollapseTimer = 4, BarsTimer = 5, IdleTimer = 6, NoticeTimer = 7,
    CalendarTimer = 8, ClockFlipTimer = 9, CopyFeedbackTimer = 11,
    ClipboardRetryTimer=12,ToolMotionTimer=13,StageFeedbackTimer=14,ToolReorderTimer=15;
constexpr UINT ForegroundMessage = WM_APP + 0x6e2, OutsideMessage = WM_APP + 0x6e3, FrameMessage = WM_APP + 0x6e4,
               PerformanceMessage = WM_APP + 0x6e5, FileIconMessage = WM_APP + 0x6e6,ToolsChangedMessage=WM_APP+0x6e7;
// Base sizes in DIP before the size option scales them.
constexpr float IdleWidth = 120, IdleHeight = 30;
constexpr float CompactWidth = 236, CompactHeight = dynamic_island::CompactShapeHeight;
constexpr float HoverGrowWidth = 12, HoverGrowHeight = 3;
constexpr float ExpandedWidth = 372, ExpandedHeight = dynamic_island::ExpandedShapeHeight;
constexpr float PageWidth = 404, PageHeight = 208;  // Reminder page.
constexpr float ReminderHeight = 228, ToolWidth = 360, ToolHeight = 184;
constexpr float HistoryWidth = 460, HistoryHeight = 286;
constexpr float HistoryTop = 62, HistoryBottom = 20, HistoryRowHeight = 64, HistoryRowStep = 70;
constexpr int HistoryTabHit = 153, HistoryBackHit = 154, HistoryRowHit = 170;
constexpr UINT CopyFeedbackDurationMs=1100;
constexpr float NoticeWidth = 340, NoticeHeight = 62;
constexpr UINT NoticeMilliseconds = 9000;
constexpr UINT NotificationMilliseconds = 10000;
constexpr int MaxReminders = 10;
// The canvas keeps this fixed size during animations, so no bitmap or render
// target is reallocated per frame; each frame presents only the live area.
// Leave room for the strongest bounce on the 404 x 208 reminder panel.
constexpr float CanvasWidth = 1536, CanvasHeight = 440;
constexpr float CompactCanvasWidth = 320, CompactCanvasHeight = 56;
constexpr std::uint32_t Green = 0x30d158;
constexpr float TopMargin = 4;
constexpr unsigned IslandMarkResource = 6209;
constexpr int ClipboardItemFirst=10000,ClipboardDeleteFirst=12000;
// Auto-hide: how long without activity before tucking, and what stays visible.
constexpr ULONGLONG IdleDelay = 3000, LeaveDelay = 1200;
constexpr float TuckedSliver = 6;
constexpr std::size_t MaxArtworkBytes = 2 * 1024 * 1024;
using Microsoft::WRL::ComPtr;

inline float Scale(IslandSize size) { return size == IslandSize::Small ? .86f : size == IslandSize::Large ? 1.4f : 1.2f; }

inline calendar::Date Today() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return {now.wYear, now.wMonth, now.wDay};
}
struct IslandReadouts {
    PerformanceDemand performance;
    bool power=false, disk=false, minutes=false, seconds=false;
};
inline IslandReadouts ReadoutsFor(const IslandDisplay& display, bool expanded) {
    IslandReadouts use;
    if (expanded) {
        using W=dynamic_island::ExpandedWidget;
        if (dynamic_island::HasExpandedWidget(display.expandedWidgets,W::System)) {
            use.performance.cpu=use.performance.memory=use.performance.gpu=true;
            use.performance.network=true;
        }
        if (dynamic_island::HasExpandedWidget(display.expandedWidgets,W::Clock)) {
            use.minutes=true;
            use.seconds=display.clockStyle==IslandClockStyle::Progress ||
                display.clockStyle==IslandClockStyle::Digital || display.clockStyle==IslandClockStyle::Pixel;
            if (const auto style=DesktopClockStyle(display.clockStyle)) use.seconds=clock::ShowsSeconds(*style);
        }
        if (dynamic_island::HasExpandedWidget(display.expandedWidgets,W::CalendarWeather) &&
            (display.calendarStyle==IslandCalendarStyle::Progress||display.calendarStyle==IslandCalendarStyle::Remaining))
            use.minutes=true;
    } else {
        using W=dynamic_island::CompactWidget;
        for (const auto widget : {display.leftWidget,display.rightWidget}) {
            use.performance.cpu |= widget==W::Cpu || widget==W::CpuMemory;
            use.performance.memory |= widget==W::Memory || widget==W::CpuMemory;
            use.performance.network |= widget==W::Network;
            use.power |= widget==W::Power || widget==W::Battery;
            use.disk |= widget==W::Disk;
            use.minutes |= widget==W::Clock;
            use.seconds |= widget>=W::DayProgress && widget<=W::YearProgress;
        }
    }
    return use;
}
inline double Seconds() {
    static LARGE_INTEGER frequency = [] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) / static_cast<double>(frequency.QuadPart);
}
inline std::wstring Duration(unsigned seconds) {
    const auto s = seconds % 60;
    return std::to_wstring(seconds / 60) + L":" + (s < 10 ? L"0" : L"") + std::to_wstring(s);
}
// Days since 1970-01-01 for a proleptic Gregorian date.
inline long long CivilDays(calendar::Date d) {
    const int y = d.year - (d.month <= 2 ? 1 : 0);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (d.month + (d.month > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<long long>(era) * 146097 + doe - 719468;
}
inline int IsoWeek(calendar::Date d) {
    const int weekday = calendar::Weekday(d), iso = weekday == 0 ? 7 : weekday;
    const auto thursday = calendar::AddDays(d, 4 - iso).value_or(d);
    return (calendar::DayOfYear(thursday) - 1) / 7 + 1;
}
// A light spring settle (about 6% overshoot) for positions, and an ease-out
// cubic for opacity; both reach exactly 1 at the end of the transition.
inline float SpringSettle(float t) {
    if (t >= 1) return 1;
    return 1 - std::exp(-6 * t) * std::cos(7 * t);
}
inline float EaseOut(float t) { t = std::clamp(t, 0.f, 1.f); return 1 - (1 - t) * (1 - t) * (1 - t); }
// The day's first festival, else its solar term; the flag marks a festival.
inline std::pair<std::wstring, bool> CalendarMark(calendar::Date d) {
    const auto lunar = calendar::LookupLunar(d);
    if (!lunar.festivals.empty()) return {text::Wide(lunar.festivals.front()), true};
    if (!lunar.solarTerm.empty()) return {text::Wide(lunar.solarTerm), false};
    return {};
}
// A solid triangle pointing left or right, its corners slightly rounded (the
// outline adds 1 DIP all round, so the outline is inset by that much).
inline void Triangle(WidgetCanvas& canvas, float cx, float cy, float width, float height, bool left, float alpha) {
    const float w = width - 2, h = height - 2;
    const float tip = cx + (left ? -w / 2 : w / 2), base = cx + (left ? w / 2 : -w / 2);
    canvas.Polygon({base, cy - h / 2, tip, cy, base, cy + h / 2}, 0xffffff, alpha, 2);
}
inline std::vector<BYTE> ArtworkBytes(const std::string& value) {
    constexpr std::string_view png = "data:image/png;base64,", jpeg = "data:image/jpeg;base64,";
    const auto prefix = value.rfind(png, 0) == 0 ? png.size() : value.rfind(jpeg, 0) == 0 ? jpeg.size() : 0;
    if (!prefix || value.size() > 2800000 || value.size() <= prefix) return {};
    DWORD bytes = 0;
    const auto count = static_cast<DWORD>(value.size() - prefix);
    if (!CryptStringToBinaryA(value.data() + prefix, count, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT, nullptr, &bytes,
                              nullptr, nullptr) || !bytes || bytes > MaxArtworkBytes)
        return {};
    std::vector<BYTE> result(bytes);
    if (!CryptStringToBinaryA(value.data() + prefix, count, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT, result.data(),
                              &bytes, nullptr, nullptr))
        return {};
    result.resize(bytes);
    return result;
}
inline std::shared_ptr<const WidgetBitmap> DecodeArtwork(const std::string& value) {
    const auto bytes = ArtworkBytes(value);
    if (bytes.empty()) return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapClipper> clip;
    ComPtr<IWICBitmapScaler> scale;
    ComPtr<IWICFormatConverter> convert;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 2048 || h > 2048)
        return {};
    const auto side = std::min(w, h);
    WICRect crop{static_cast<INT>((w - side) / 2), static_cast<INT>((h - side) / 2), static_cast<INT>(side),
                 static_cast<INT>(side)};
    const auto output = std::min(128u, side);
    if (FAILED(factory->CreateBitmapClipper(&clip)) || FAILED(clip->Initialize(frame.Get(), &crop)) ||
        FAILED(factory->CreateBitmapScaler(&scale)) ||
        FAILED(scale->Initialize(clip.Get(), output, output, WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&convert)) ||
        FAILED(convert->Initialize(scale.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom)))
        return {};
    auto bitmap = std::make_shared<WidgetBitmap>();
    bitmap->width = bitmap->height = output;
    bitmap->pixels.resize(static_cast<std::size_t>(output) * output);
    if (FAILED(convert->CopyPixels(nullptr, output * 4, output * output * 4,
                                   reinterpret_cast<BYTE*>(bitmap->pixels.data()))))
        return {};
    return bitmap;
}
// A lively accent taken from the artwork for the spectrum, like iOS.
inline std::uint32_t Accent(const std::shared_ptr<const WidgetBitmap>& cover) {
    constexpr std::uint32_t fallback = 0x30d158;
    if (!cover || cover->pixels.empty()) return fallback;
    double r = 0, g = 0, b = 0, weight = 0;
    for (const auto pixel : cover->pixels) {
        const double a = (pixel >> 24) / 255.0;
        if (a < .5) continue;
        const double pr = ((pixel >> 16) & 255) / a, pg = ((pixel >> 8) & 255) / a, pb = (pixel & 255) / a;
        const double high = std::max({pr, pg, pb}), low = std::min({pr, pg, pb});
        const double w = .05 + (high - low) / 255.0;  // Favour saturated pixels.
        r += pr * w; g += pg * w; b += pb * w; weight += w;
    }
    if (weight <= 0) return fallback;
    r /= weight; g /= weight; b /= weight;
    const double high = std::max({r, g, b}), low = std::min({r, g, b});
    if (high - low < 24) return 0xffffff;  // Grey artwork: white bars.
    // Brighten so the bars read on black.
    const double boost = 235.0 / std::max(1.0, high);
    const auto channel = [&](double v) { return static_cast<std::uint32_t>(std::clamp(v * boost, 0.0, 255.0)); };
    return (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

struct Spring {
    float x = 0, v = 0, target = 0;
    void Snap(float value) { x = target = value; v = 0; }
    // Damped spring; stiffness/damping chosen for a short, slight overshoot.
    void Step(float dt, float stiffness, float damping) {
        const float a = -stiffness * (x - target) - damping * v;
        v += a * dt;
        x += v * dt;
    }
    bool Settled() const { return std::abs(x - target) < .05f && std::abs(v) < .05f; }
};
struct SpringParameters { float stiffness, damping; };
// Scaling stiffness by rate squared and damping by rate changes duration
// without changing the damping ratio. Only the size springs gain overshoot.
inline SpringParameters MotionParameters(int axis, const IslandDisplay& display) {
    static constexpr float stiffness[6] = {210,260,300,170,260,230};
    static constexpr float damping[6] = {21,24,34,24,30,30};
    const float rate=display.animationSpeed==IslandAnimationSpeed::Slow?.55f:
        display.animationSpeed==IslandAnimationSpeed::Fast?1.75f:1.f;
    const float bounce=axis<2?(display.bounce==IslandBounce::Subtle?1.25f:
        display.bounce==IslandBounce::Bouncy?.64f:1.f):1.f;
    return {stiffness[axis]*rate*rate,damping[axis]*rate*bounce};
}

struct IslandWindow::Impl {
    HINSTANCE instance;
    Act act;
    Seek seek;
    HWND hwnd = nullptr;
    unsigned dpi = 96;
    widget::Preferences prefs;
    IslandDisplay display;
    std::optional<IslandMonitor> targetMonitor;
    IslandPresentation view;
    std::unique_ptr<WidgetCanvas> canvas;
    LayeredSurface surface;
    WidgetBitmap bitmap;
    IslandShapeMask shapeMask;
    std::unique_ptr<Impl> preview;
    std::shared_ptr<const WidgetBitmap> cover;
    std::string coverKey;
    std::uint32_t accent = 0x30d158;
    bool expanded = false, hoverExpanded = false, hovered = false, suppressed = false, visible = false;
    int pressed = -1, hoverHit = -1;
    static constexpr int SeekHit = 4;
    WidgetRect seekBand;
    double seekPreview = 0, seekDuration = 0;
    POINT pressPoint{};
    bool draggingFile=false;
    bool homeSelectedExplicitly=false;
    Spring width, height, presence, tuck, shape; // shape: 0 capsule, 1 attached.
    Spring pageFade;  // 0 right after a page change, 1 settled.
    float workspaceReveal=0; // Content opacity must not reverse with the shell's bounce.
    Spring previewScale;
    bool sampleRendering=false;
    IslandPage page = IslandPage::Music;
    calendar::Date today = Today();
    IslandTodoSource todos;
    struct CalendarInfo {
        std::wstring lunarDate, mark;
        bool festival = false;
    };
    std::map<int, CalendarInfo> calendarInfo;
    std::vector<IslandTodo> todoRows;
    bool todoCacheValid = false;
    bool todoWritable = true;
    float todoScroll = 0;
    dynamic_island::Weather weather;  // Projection of the weather component.
    CompactData compactData;
    IslandClockFlipState clockFlip;
    IslandDesktopCards desktopCards;
    ULONGLONG vinylAt=0;
    VinylAnimator vinyl;
    bool vinylMotion=false;
    std::shared_ptr<IslandToolsData> tools=std::make_shared<IslandToolsData>();
    bool fileDragOver=false;
    unsigned fileDragCount=0,clipboardRetries=0;
    std::vector<std::wstring> arrivingFiles;
    double fileArrivalAt=-1;
    unsigned stagedCount=0;
    bool clipboardListening = false,fileDropAttached=false;
    std::size_t clipboardOffset=0,fileOffset=0;
    organizer::Interaction toolInteraction;
    OrganizerMotion toolMotion;
    std::optional<OrganizerPoint> toolPointer;
    OrganizerPoint toolDragOffset;
    std::string toolPrimary;
    std::vector<std::string> toolDragOrigin;
    IslandPage toolDragPage=IslandPage::Clipboard;
    double toolMotionAt=0,toolScrollAt=0;
    OrganizerIconCache fileIcons;
    OrganizerDropTarget fileDrop;
    std::atomic<HWND> fileIconTarget{nullptr};
    bool copyFeedback=false;
    int copiedHit=-1;
    DWORD selfCopySequence=0,lastClipboardSequence=0;
    DWORD quietClipboardSequence=0;
    // Keep samples warm for the window's lifetime: the worker posts
    // here, and the UI thread reads the latest snapshot.
    std::atomic<HWND> performanceTarget{nullptr};
    PerformanceMonitor performance{[this] {
        if (const HWND target = performanceTarget.load()) PostMessageW(target, PerformanceMessage, 0, 0);
    }};
    std::optional<performance::Snapshot> performanceSample;
    bool sampleFresh=false;
    struct Notice {
        std::string id;
        std::wstring title, time;
        bool transient = false;
        std::function<void()> activate;
        ULONGLONG expiresAt = 0;
        std::shared_ptr<const WidgetBitmap> icon{};
        std::string coalesceKey{};
        unsigned durationMs = NotificationMilliseconds;
        std::function<void(bool)> presented{};
        bool presentationActive = false;
        std::function<float()> audioLevel{};
        std::function<bool()> audioPlaying{};
        std::function<std::wstring()> voiceCaption{};
        std::function<void()> shown{};
        bool update = false;
    };
    std::optional<Notice> notice;
    bool notificationDetail = false;
    float notificationScroll = 0, notificationContentHeight = 0;
    std::shared_ptr<const std::vector<IslandHistoryEntry>> history;
    std::function<bool(std::uint64_t)> openHistoryEntry;
    std::function<void(std::uint64_t)> deleteHistoryEntry;
    float historyScroll = 0;
    std::uint64_t historyDetail = 0;
    float historyDetailScroll = 0, historyDetailHeight = 0;
    struct HistoryAction {
        WidgetRect bounds;
        std::uint64_t id;
        bool remove;
    };
    std::vector<HistoryAction> historyActions;
    std::vector<Notice> reminders;  // Newest first, at most MaxReminders.
    std::deque<Notice> queued;      // Notices waiting for the current one to finish.
    NotificationIconCache notificationIcons;
    mutable std::string notificationDisplayStatus;
    std::function<bool()> notificationAllowed;
    bool transientLayer = false;
    int pageDirection = 1;          // +1 slides in from the right, -1 from the left.
    std::vector<WidgetRect> reminderRows;
    struct WorkspaceHit { WidgetRect rect; int action; std::optional<IslandTodo> todo; };
    struct WorkspaceWidgetHit { WidgetRect rect; dynamic_island::ExpandedWidget widget; };
    std::vector<WorkspaceHit> workspaceHits;
    std::vector<WorkspaceHit> toolHits;
    std::vector<WorkspaceWidgetHit> workspaceWidgets;
    // Calendar module: the shown month and selected day reset to today on
    // every expansion. Transitions are short time-based curves repainted by
    // the shared vblank clock only while they run.
    static constexpr int CalendarDayHit=900,CalendarPrevHit=940,CalendarNextHit=941,CalendarTodayHit=942,CalendarAreaHit=950;
    static constexpr int VinylAreaHit=740;
    static constexpr int WorkspaceEditFirst=1000;
    struct CalendarMotion { double start=-1; int direction=1; calendar::Date from{}; };
    calendar::Date calendarSelected{};
    std::optional<IslandAlmanacReading> almanacReading;
    int calendarYear=0,calendarMonth=0;
    CalendarMotion monthMotion,dayMotion;
    int calendarHover=-1,calendarHoverBefore=-1;
    double calendarHoverAt=-1,calendarPillAt=-1,calendarWheelAt=-1;
    bool calendarPill=false;
    float viewSlide=0;  // Horizontal page offset applied around the expanded content.
    FrameClock clock;
    bool clockRunning = false;
    bool contentRequested = false;
    HMONITOR refreshMonitor = nullptr;
    LONGLONG refreshPeriod = 0;
    ULONGLONG refreshRetryAt = 0;
    double lastSeconds = 0;
    float drawnWidth = 0, drawnHeight = 0;
    // Retain a stable allocation through transitions; release expanded high
    // water pixels once the compact shape has settled.
    float canvasWidth=480,canvasHeight=260;
    ULONGLONG activeUntil = 0;
    ULONGLONG automaticActiveUntil = 0;
    HWINEVENTHOOK foregroundHook = nullptr;
    bool watchingOutside=false;
    bool menuOpen = false, animating = false;
    bool glassSuspended = false;
    WidgetMaterialRuntime glass;
    IceMaterialParameters lastGlass{};
    EditWidget editWidget;
    static inline std::vector<Impl*> instances;
    static inline HHOOK outsideHook=nullptr;  // Shared only while at least one island is expanded.

    Impl(HINSTANCE i, Act a, std::function<bool()> allow = {}, EditWidget edit = {}, Seek jump = {})
        : instance(i), act(std::move(a)), seek(std::move(jump)), notificationAllowed(std::move(allow)), editWidget(std::move(edit)) {}
    ~Impl() { Stop(); }

    float LiveScale(bool open) const {
        const float panel = !open || display.expandedSize==IslandSize::Standard ? 1.f :
            display.expandedSize==IslandSize::Small ? .84f : 1.18f;
        const float scale = Scale(display.size) * (std::clamp(display.scalePercent,70u,150u) / 100.f) * panel;
        if(!display.compactCanvas || !targetMonitor)return scale;
        // Preserve access to the full expanded controls on small/high-DPI screens.
        // Use one upper bound across all pages so changing panels does not resize text.
        const auto& area=targetMonitor->work;
        const float unit=96.f/static_cast<float>(dpi);
        const float availableWidth=(area.right-area.left)*unit-16.f;
        const float availableHeight=(area.bottom-area.top)*unit-display.topOffsetDip;
        return std::max(.25f,std::min({scale,availableWidth/HistoryWidth,
            availableHeight/(HistoryHeight+TopMargin),8.f*unit}));
    }
    float ScaleFactor() const {
        if(!sampleRendering)return LiveScale(expanded);
        // The large, strongest-bounce workspace can exceed the fixed preview
        // viewport mid-flight. Fit that foreground while keeping desktop size.
        return std::min({previewScale.x,936.f/std::max(1.f,width.x),284.f/std::max(1.f,height.x)});
    }
    // Effective DPI folds the size option into the canvas, so layouts stay in base DIP.
    unsigned CanvasDpi() const { return static_cast<unsigned>(std::lround(static_cast<float>(dpi) * ScaleFactor())); }
    int Px(float value) const { return static_cast<int>(std::lround(value * static_cast<float>(CanvasDpi()) / 96.f)); }
    unsigned LayoutDpi(bool open) const {
        return sampleRendering ? CanvasDpi() :
            static_cast<unsigned>(std::lround(static_cast<float>(dpi) * LiveScale(open)));
    }
    // Switching the target DPI must not resize content that is still visible
    // from the other state. Both layouts use their own settled pixel grid.
    float LayoutScale(bool open) const {
        return static_cast<float>(LayoutDpi(open)) / static_cast<float>(CanvasDpi());
    }
    float CenterOffset(float w, float layoutWidth, bool open) const {
        const int half = static_cast<int>(std::lround(layoutWidth * LayoutDpi(open) / 192.f));
        return static_cast<float>(Px(w) / 2 - half) * 96.f / static_cast<float>(CanvasDpi());
    }
    float ShownTop(const MONITORINFO& info,float mix) const {
        // The gap belongs to the desktop anchor, not the expanded panel.
        const float floating=static_cast<float>(info.rcWork.top + std::lround(TopMargin * LayoutDpi(false) / 96.f));
        const int offset=MulDiv(static_cast<int>(std::min(display.topOffsetDip,120u)),static_cast<int>(dpi),96);
        return floating+(static_cast<float>(info.rcMonitor.top)-floating)*mix+static_cast<float>(offset);
    }
    bool HasMedia() const { return view.media.available; }
    // A paused track keeps its compact music capsule (cover, title, resting
    // bars). Hiding it on pause made the capsule flash back to the selected
    // readout and look like the artwork had been lost.
    bool CompactPlaybackShown() const {
        return display.compactPlayback && !sampleRendering && HasMedia();
    }
    bool CompactMedia() const {
        return CompactPlaybackShown() || (HasMedia() && !display.compactWidgetsOnly && !HasCompactWidgets());
    }
    bool HasCompactWidgets() const {
        return display.leftWidget!=dynamic_island::CompactWidget::None||display.rightWidget!=dynamic_island::CompactWidget::None;
    }
    bool ReadMonitor(MONITORINFO& info) const {
        if(targetMonitor){info.rcMonitor=targetMonitor->bounds;info.rcWork=targetMonitor->work;info.dwFlags=targetMonitor->primary?MONITORINFOF_PRIMARY:0;return true;}
        return GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info)!=FALSE;
    }
    bool Glass() const { return display.material == IslandMaterial::Liquid || display.material == IslandMaterial::Frosted; }
    bool Acrylic() const { return display.material == IslandMaterial::Acrylic; }
    bool AboveApplications() const { return display.topmost || transientLayer; }
    bool Attached() const {return display.shape==IslandShape::Standard;}
    bool Wanted() const { return !suppressed; }  // The idle pill always shows.
    bool Workspace() const {
        return display.expandedWidgets.size()!=1||display.expandedWidgets.front()!=dynamic_island::ExpandedWidget::Music||
            display.musicStyle!=IslandMusicStyle::Standard;
    }
    struct WorkspaceGeometry { float width,height; };
    // One row: retain each module's proportions, fitting the complete row on
    // narrow displays rather than wrapping or squeezing individual contents.
    static constexpr float WorkspacePad=18,WorkspaceTop=30,WorkspaceBottom=14,WorkspaceGap=18,ModuleHeight=144;
    static constexpr float TodoRowHeight=24,TodoListTop=28,TodoListBottom=ModuleHeight-20;
    static constexpr int TodoVisibleHitSlots=6;
    float WidgetWidth(dynamic_island::ExpandedWidget value) const {
        using W=dynamic_island::ExpandedWidget;
        constexpr float wide=ModuleHeight*400.f/190.f;
        switch(value){
        case W::Music:return display.musicStyle==IslandMusicStyle::Vinyl?ModuleHeight:
            display.musicStyle==IslandMusicStyle::WideVinyl?wide:232.f;
        case W::CalendarWeather:return DesktopCalendarStyle(display.calendarStyle)?ModuleHeight:
            display.calendarStyle==IslandCalendarStyle::ChineseAlmanac?IslandAlmanacWidth:300.f;
        case W::Focus:return 130;case W::System:return 276;case W::Todos:return 232;
        case W::Clock:return display.clockStyle==IslandClockStyle::Gradient?wide:
            DesktopClockStyle(display.clockStyle)?ModuleHeight:200.f;
        case W::Countdown:return display.countdownStyle==IslandCountdownStyle::Standard?248.f:320.f;}
        return 180;
    }
    float WidgetHeight(dynamic_island::ExpandedWidget value) const {
        if(value==dynamic_island::ExpandedWidget::Countdown)
            return display.countdownStyle==IslandCountdownStyle::Standard?208.f:144.f;
        if(value==dynamic_island::ExpandedWidget::Focus)return 154.f;
        return value==dynamic_island::ExpandedWidget::CalendarWeather&&display.calendarStyle==IslandCalendarStyle::ChineseAlmanac
            ?208.f:ModuleHeight;
    }
    float WorkspaceHeight() const {
        float result=ModuleHeight;
        for(const auto item:display.expandedWidgets)result=std::max(result,WidgetHeight(item));
        return result;
    }
    float WorkspaceNaturalWidth() const {
        const auto count=display.expandedWidgets.size();
        if(!count)return 372;
        float result=WorkspacePad*2+static_cast<float>(count-1)*WorkspaceGap;
        for(const auto item:display.expandedWidgets)result+=WidgetWidth(item);
        return result;
    }
    WorkspaceGeometry WorkspaceSize() const {
        if(display.expandedWidgets.empty())return {372,WorkspaceTop+WorkspaceHeight()+WorkspaceBottom};
        const float desired=WorkspaceNaturalWidth();
        float available=CanvasWidth;
        MONITORINFO monitor{sizeof(monitor)};
        if(!sampleRendering&&ReadMonitor(monitor))
            available=std::max(280.f,static_cast<float>(monitor.rcWork.right-monitor.rcWork.left)*96.f/
                (static_cast<float>(dpi)*LiveScale(true))-24);
        available=std::min(available,CanvasWidth);
        const float fit=std::min(1.f,available/desired);
        return {desired*fit,WorkspaceTop+(WorkspaceHeight()+WorkspaceBottom)*fit};
    }
    float ToolPanelWidth(float panelWidth = ToolWidth) const {
        float available=CanvasWidth;
        MONITORINFO monitor{sizeof(monitor)};
        if(!sampleRendering&&ReadMonitor(monitor))
            available=std::max(280.f,static_cast<float>(monitor.rcWork.right-monitor.rcWork.left)*96.f/
                (static_cast<float>(dpi)*LiveScale(true))-24);
        return std::min(panelWidth,std::min(available,CanvasWidth));
    }
    bool ToolPage() const {return page==IslandPage::Clipboard||page==IslandPage::Files;}

    void Targets() {
        shape.target=Attached()?1.f:0.f;
        if (reminders.empty() && page == IslandPage::Reminder) page = IslandPage::Music;
        if (!homeSelectedExplicitly&&!Workspace() && !HasMedia() && page == IslandPage::Music && !reminders.empty()) page = IslandPage::Reminder;
        if(copyFeedback){width.target=236;height.target=34;}
        else if (notificationDetail && notice) { width.target = PageWidth; height.target = PageHeight; }
        else if (notice && !expanded) { width.target = NoticeWidth; height.target = NoticeHeight; }
        else if (expanded && page == IslandPage::Reminder) { width.target = PageWidth; height.target = ReminderHeight; }
        else if (expanded && page == IslandPage::History) { width.target = ToolPanelWidth(HistoryWidth); height.target = HistoryHeight; }
        else if (expanded && ToolPage()) { width.target = ToolPanelWidth(); height.target = ToolHeight; }
        else if (expanded) {
            const auto size=WorkspaceSize();
            width.target=Workspace()?size.width:ExpandedWidth;
            height.target=Workspace()?size.height:ExpandedHeight;
        }
        else if (CompactMedia()) {
            width.target = CompactWidth + (hovered ? HoverGrowWidth : 0);
            height.target = CompactHeight + (hovered ? HoverGrowHeight : 0);
        } else {
            width.target = IdleWidth + (hovered ? HoverGrowWidth * .5f : 0);
            height.target = IdleHeight + (hovered ? HoverGrowHeight * .5f : 0);
        }
        if(!expanded&&!notice&&!CompactPlaybackShown()&&HasCompactWidgets()){
            width.target=260.f;height.target=36.f;
        }
        presence.target = Wanted() ? 1.f : 0.f;
        const bool idle = display.autoHide && GetTickCount64() >= std::max(activeUntil, automaticActiveUntil);
        tuck.target = idle && !hovered && !expanded && !notice ? 1.f : 0.f;
    }
    void SyncIdleTimer() {
        if (!hwnd) return;
        const auto now = GetTickCount64();
        const auto until = std::max(activeUntil, automaticActiveUntil);
        if (display.autoHide && until > now) SetTimer(hwnd, IdleTimer, static_cast<UINT>(until - now) + 20, nullptr);
        else KillTimer(hwnd, IdleTimer);
    }
    // Keeps the island out for a while after something happens, then tucks it.
    void Activity(ULONGLONG hold = IdleDelay, bool animate = true) {
        activeUntil = std::max(activeUntil, GetTickCount64() + hold);
        SyncIdleTimer();
        if (!hwnd || !display.autoHide) return;
        if (animate) Animate();
    }
    void AutomaticActivity(ULONGLONG hold = IdleDelay, bool animate = true) {
        if (!display.autoPopupEnabled) return;
        automaticActiveUntil = std::max(automaticActiveUntil, GetTickCount64() + hold);
        SyncIdleTimer();
        if (animate && hwnd && display.autoHide) Animate();
    }
    void ReconcileAutoPopup() {
        if (!hwnd) return;
        // Keep recording queued clipboard data, including a busy retry, without
        // showing a popup for the clipboard contents from before this change.
        quietClipboardSequence = GetClipboardSequenceNumber();
        if (!display.autoPopupEnabled) {
            automaticActiveUntil = 0;
            if (copyFeedback) {
                copyFeedback = false;
                KillTimer(hwnd, CopyFeedbackTimer);
                SyncNoticeLayer();
            }
        }
        SyncIdleTimer();
    }
    // Island motion is owned by Ice: visibility and the island's own
    // animation speed/bounce settings decide how it moves. The Windows
    // reduced-motion preference must not snap its springs.
    static constexpr bool Animations() { return true; }
    // Starts or continues the spring animation toward the current targets.
    void Animate() {
        if (!hwnd) return;
        Targets();
        if (presence.target > 0 && !visible) {
            // Appear as a small, already visible droplet that springs open,
            // like the iOS island. Starting at half width and zero alpha made
            // the early frames invisible, so the island looked like it popped
            // straight to its final size instead of unfolding frame by frame.
            width.Snap(width.target * .25f);
            height.Snap(height.target * .5f);
            presence.Snap(.45f);
            Targets();  // Snap() also moved the targets.
            Show(true);
        }
        SyncPerformance();
        RefreshReadouts();
        Pulse();
        if (suppressed || !Animations()) { Settle(); return; }
        // Step once per composed display frame (DwmFlush) with a precise clock;
        // a 15 ms timer drifts against the 15.6 ms tick and visibly judders.
        // Let the vblank callback draw the first and every subsequent frame:
        // drawing synchronously here used to anchor the trajectory to a stale
        // or unaligned vblank and could update the same refresh twice.
        if (!animating) {
            animating = true;
            lastSeconds = Seconds();
            if (!clockRunning) { clock.Start(hwnd, FrameMessage); clockRunning = true; }
        }
    }
    void Settle() {
        if (!hwnd) return;
        Targets();
        width.Snap(width.target);
        height.Snap(height.target);
        presence.Snap(presence.target);
        tuck.Snap(tuck.target);
        pageFade.Snap(1);
        shape.Snap(shape.target);
        StopClock();
        if (presence.x <= 0) { Show(false); return; }
        if (!visible) Show(true);
        SyncPerformance();
        RefreshReadouts();
        Place();
    }
    void StopClock() {
        if (animating) animating = false;
        if (hwnd) KillTimer(hwnd, AnimationTimer);
        trajectory.clear();
        keyframes.clear();
        shapeFrames.clear();
        PauseClockIfIdle();
    }
    // Secondary motion inside the island (calendar transitions, clock flip,
    // tool reorder, file arrival) shares the shell's vblank clock instead of
    // waking a 15/16 ms timer. The single FrameClock thread stops as soon as
    // neither the shell nor any content animation needs a frame.
    bool ContentAnimating() const {
        const ULONGLONG tick = GetTickCount64();
        return CalendarAnimating() ||
            (ClockFlipShown() && clockFlip.Active(tick)) ||
            (fileArrivalAt >= 0 && Seconds() - fileArrivalAt <= .42) ||
            (expanded && ToolPage() && (toolMotion.Active() || toolInteraction.Dragging()));
    }
    void EnsureContentClock() {
        if (!hwnd) return;
        contentRequested = true;
        if (!clockRunning) { clock.Start(hwnd, FrameMessage); clockRunning = true; }
    }
    void PauseClockIfIdle() {
        if (!clockRunning) return;
        if (!animating && !contentRequested && !ContentAnimating()) {
            clock.Pause();
            clockRunning = false;
        }
    }
    void ContentTick() {
        if (!hwnd) return;
        const bool wasRequested = contentRequested;
        if (fileArrivalAt >= 0 && Seconds() - fileArrivalAt > .42) {
            fileArrivalAt = -1;
            arrivingFiles.clear();
        }
        if (ClockFlipShown()) {
            if (!clockFlip.Active(GetTickCount64())) clockFlip.Stop();
        } else clockFlip.Stop();
        if (toolInteraction.Dragging() && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
            EndToolDrag(false);
        } else if (expanded && ToolPage()) {
            if (const int direction = ToolScrollDirection(); direction && Seconds() - toolScrollAt >= .16) {
                auto& offset = page == IslandPage::Clipboard ? clipboardOffset : fileOffset;
                if (direction < 0) --offset; else ++offset;
                toolScrollAt = Seconds();
                PreviewToolDrag();
            }
        }
        contentRequested = ContentAnimating();
        if (!animating && (contentRequested || wasRequested)) Place();
        PauseClockIfIdle();
    }
    // The motion is sampled ahead (every TrajectoryStepMs, from the current
    // state to rest) whenever it starts or its targets change. Each frame reads
    // it at the moment the frame reaches the screen, and the glass is handed
    // the same curve, so the capsule's glass follows it on every refresh even
    // when this thread runs a frame late (it repeated a size, then jumped).
    static constexpr float TrajectoryStepMs = 2;
    struct Motion { float x[6], v[6]; };
    std::vector<Motion> trajectory;
    LONGLONG trajectoryStart = 0;
    float trajectoryTargets[6]{};
    IslandAnimationSpeed trajectorySpeed=IslandAnimationSpeed::Normal;
    IslandBounce trajectoryBounce=IslandBounce::Normal;
    Motion sampled{};
    std::vector<IceMaterialKeyframe> keyframes;
    std::vector<float> shapeFrames;
    std::array<Spring*, 6> Springs() { return {&width, &height, &presence, &tuck, &pageFade,&shape}; }
    static LONGLONG QpcFrequency() {
        static const LONGLONG frequency = [] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f.QuadPart; }();
        return frequency;
    }
    // The refresh this frame is shown on: the next vblank of the island's own
    // display, as the glass counts it. (DWM's timing info follows the fastest
    // monitor, 180 Hz next to a 100 Hz island, and was off by up to 8 ms.)
    void InvalidateDisplayTiming() {
        refreshMonitor = nullptr;
        refreshPeriod = 0;
        refreshRetryAt = 0;
    }
    LONGLONG NextDisplayQpc(LONGLONG* outPeriod = nullptr) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const HMONITOR current = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
        if (!refreshPeriod || current != refreshMonitor ||
            (refreshRetryAt && GetTickCount64() >= refreshRetryAt)) {
            // Display-mode enumeration belongs to configuration changes, not
            // every frame. Keep checking the monitor so crossing screens still
            // picks the correct period without changing the motion's clock.
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            MONITORINFOEXW monitor{};
            monitor.cbSize = sizeof(monitor);
            const bool read = GetMonitorInfoW(current, &monitor) &&
                EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1;
            const double hz = read ? mode.dmDisplayFrequency : 60.0;
            refreshMonitor = current;
            refreshPeriod = static_cast<LONGLONG>(static_cast<double>(QpcFrequency()) / hz);
            // Hot-plug and driver recovery may briefly make enumeration fail.
            // Retry without turning that transient fallback into a permanent
            // 60 Hz cache or querying a broken driver on every display frame.
            refreshRetryAt = read ? 0 : GetTickCount64() + 1000;
        }
        const LONGLONG period = refreshPeriod;
        if (outPeriod) *outPeriod = period;
        const LONGLONG vblank = clock.LastVBlank();
        if (!vblank || now.QuadPart - vblank > 4 * period) return now.QuadPart + period;
        return vblank + std::max<LONGLONG>(1, (now.QuadPart - vblank + period - 1) / period) * period;
    }
    bool Resting(const Motion& m) const {
        const auto s = const_cast<Impl*>(this)->Springs();
        for (int i : {0, 1, 3, 4})
            if (std::abs(m.x[i] - s[i]->target) >= .05f || std::abs(m.v[i]) >= .05f) return false;
        return std::abs(m.x[2] - s[2]->target) < .02f&&std::abs(m.x[5]-s[5]->target)<.001f&&std::abs(m.v[5])<.005f;
    }
    void BuildTrajectory(LONGLONG start) {
        auto s = Springs();
        trajectory.clear();
        keyframes.clear();
        shapeFrames.clear();
        trajectoryStart = start;
        trajectorySpeed=display.animationSpeed;trajectoryBounce=display.bounce;
        Spring work[6];
        Motion m{};
        for (int i = 0; i < 6; ++i) { work[i] = *s[i]; m.x[i] = work[i].x; m.v[i] = work[i].v; trajectoryTargets[i] = work[i].target; }
        trajectory.push_back(m);
        sampled = m;
        SpringParameters parameters[6];
        for(int i=0;i<6;++i)parameters[i]=MotionParameters(i,display);
        for (int n = 0; n < 2000 && !Resting(m); ++n) {
            for (int i = 0; i < 6; ++i) work[i].Step(TrajectoryStepMs / 1000, parameters[i].stiffness, parameters[i].damping);
            work[2].x = std::clamp(work[2].x, 0.f, 1.f);
            for (int i = 0; i < 6; ++i) { m.x[i] = work[i].x; m.v[i] = work[i].v; }
            trajectory.push_back(m);
        }
    }
    double TrajectoryIndex(LONGLONG at) const {
        return static_cast<double>(at - trajectoryStart) * 1000.0 / static_cast<double>(QpcFrequency()) / TrajectoryStepMs;
    }
    void SampleTrajectory(LONGLONG at) {
        const double t = std::clamp(TrajectoryIndex(at), 0.0, static_cast<double>(trajectory.size() - 1));
        const auto index = static_cast<std::size_t>(t);
        const auto& a = trajectory[index];
        const auto& b = trajectory[std::min(index + 1, trajectory.size() - 1)];
        const float f = static_cast<float>(t - static_cast<double>(index));
        auto s = Springs();
        for (int i = 0; i < 6; ++i) {
            s[i]->x = sampled.x[i] = a.x[i] + (b.x[i] - a.x[i]) * f;
            s[i]->v = sampled.v[i] = a.v[i] + (b.v[i] - a.v[i]) * f;
        }
    }
    void Frame() {
        LONGLONG period = 0;
        const LONGLONG shownAt = NextDisplayQpc(&period);
        auto s = Springs();
        // Something snapped a spring since the last sample: start again from it.
        bool untouched = !trajectory.empty();
        for (int i = 0; i < 6 && untouched; ++i) untouched = s[i]->x == sampled.x[i] && s[i]->v == sampled.v[i];
        bool retarget = !untouched || trajectorySpeed!=display.animationSpeed || trajectoryBounce!=display.bounce;
        for (int i = 0; i < 6; ++i) retarget |= s[i]->target != trajectoryTargets[i];
        // The spring state we integrate from belongs to the previous refresh
        // (shownAt - period). Anchor a new trajectory there, before sampling
        // this frame, so the frame we are about to present is already one
        // refresh into the motion instead of spending its first visible frame
        // on the unchanged t=0 state; the glass timeline starts on the same
        // tick and stays in lockstep.
        if (retarget) BuildTrajectory(shownAt - period);
        SampleTrajectory(shownAt);
        const bool done = TrajectoryIndex(shownAt) >= static_cast<double>(trajectory.size() - 1);
        if (done) {
            StopClock();
            pageFade.Snap(1);
            width.Snap(width.target);
            height.Snap(height.target);
            presence.Snap(presence.target);
            tuck.Snap(tuck.target);
            shape.Snap(shape.target);
            if (presence.x <= 0) { Show(false); return; }
            SyncPerformance();
        }
        Place();
    }
    // Playback bars are drawn on the compact capsule and the music page only;
    // the repaint timer runs just while they are visible.
    bool BarsShown() const {
        if (tuck.target>=1 || !ContentShown()) return false;
        if (notice && notice->transient && notice->audioLevel)
            return notice->presentationActive && (!notice->audioPlaying || notice->audioPlaying());
        return view.media.playing && !notice && !copyFeedback &&
               (!expanded ? CompactMedia() :
                page == IslandPage::Music && (!Workspace()||dynamic_island::HasExpandedWidget(display.expandedWidgets,dynamic_island::ExpandedWidget::Music)));
    }
    void Pulse() {
        if (!hwnd) return;
        const bool running=BarsShown();
        // The vinyl card owns the fast timer while its tonearm swings, the
        // record spins or coasts down, and the needle sways in the groove.
        const bool vinylShown=tuck.target<1&&expanded&&!notice&&!copyFeedback&&ContentShown()&&
            page==IslandPage::Music&&Workspace()&&
            dynamic_island::HasExpandedWidget(display.expandedWidgets,dynamic_island::ExpandedWidget::Music)&&
            display.musicStyle!=IslandMusicStyle::Standard&&Animations();
        if (vinylShown) vinyl.SetSeated(HasMedia()&&view.media.playing);
        vinylMotion=vinylShown&&vinyl.Animating();
        if (!vinylMotion) vinylAt=0;
        if (running||vinylMotion) SetTimer(hwnd, BarsTimer, notice && notice->voiceCaption ? 30 : vinylMotion ? 33 : 80, nullptr);
        else KillTimer(hwnd, BarsTimer);
    }
    void Show(bool show) {
        if (!hwnd) return;
        if (visible == show && (!show || (IsWindowVisible(hwnd) && !IsIconic(hwnd)))) return;
        if(!show)StopClockFlip();
        visible = show;
        if (!show) { Pulse(); SyncPerformance(); DetachGlass(); ForgetAcrylicWindow(hwnd); window_layer::WantHidden(hwnd); ShowWindow(hwnd, SW_HIDE); return; }
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        // The first bitmap is composed before IsWindowVisible becomes true.
        GetLocalTime(&compactData.time);
        SyncDate();
        Place();
        if (AboveApplications())
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            desktop_level::Place(hwnd, true);
        }
        Pulse();
    }
    bool Place() {
        if (!hwnd || !canvas || !visible) return false;
        MONITORINFO info{sizeof(info)};
        if (!ReadMonitor(info)) return false;
        // Centre on the composed bitmap so every animation frame stays symmetric.
        const int center = info.rcWork.left + (info.rcWork.right - info.rcWork.left) / 2;
        // Tucked, the capsule slides up past the very top of the screen, leaving a
        // sliver that the pointer can reach to bring it back.
        const float mix=std::clamp(shape.x,0.f,1.f);
        const float shown=ShownTop(info,mix);
        // Quantize the two sides together, otherwise alternating odd/even
        // HWND widths move the centre by half a pixel on successive frames.
        const int halfWidth = std::max(1, Px(std::clamp(width.x, 1.f, CanvasWidth) * .5f));
        const int liveWidth = 2 * halfWidth;
        const int liveHeight = std::max(1, Px(std::clamp(height.x, 1.f, CanvasHeight)));
        const float tucked = static_cast<float>(info.rcMonitor.top + Px(TuckedSliver) - liveHeight);
        POINT at{center - halfWidth,
                 static_cast<LONG>(std::lround(shown + (tucked - shown) * std::clamp(tuck.x, 0.f, 1.2f)))};
        if (!Draw(&at, liveWidth)) return false;
        const auto opacity = static_cast<BYTE>(std::lround(std::clamp(presence.x, 0.f, 1.f) * 255));
        if (!surface.Upload(bitmap, static_cast<unsigned>(liveWidth), static_cast<unsigned>(liveHeight)) ||
            !surface.Compose(hwnd, at, {liveWidth, liveHeight}, {}, opacity)) return false;
        SubmitGlass();
        return true;
    }

    // The canvas DPI switches at the start of a transition. Derive the
    // contour from the physical height, so the very first frame of a collapse
    // still has the same corners as the expanded panel.
    float ShapeScale(float h) const {
        return dynamic_island::IslandShapeScale(h, LayoutScale(false), LayoutScale(true));
    }
    float RadiusFor(float h) const {
        const float scale = ShapeScale(h);
        const float e = std::clamp((h / scale - CompactHeight) / (ExpandedHeight - CompactHeight), 0.f, 1.f);
        return std::min(h / 2, h / 2 + (30 * scale - h / 2) * e);
    }
    float Radius() const { return RadiusFor(height.x); }
    // The glass's copy of the trajectory: where Place puts the capsule at each
    // sample, in DIP from the window's current origin (lensOverride 2 fixes
    // that origin when the timeline is handed over).
    bool BuildKeyframes() {
        MONITORINFO info{sizeof(info)};
        RECT window{};
        if (!ReadMonitor(info) || !GetWindowRect(hwnd, &window)) return false;
        const float px = static_cast<float>(CanvasDpi()) / 96, dipScale = static_cast<float>(dpi) / 96, scale = px / dipScale;
        const float center = static_cast<float>(info.rcWork.left + (info.rcWork.right - info.rcWork.left) / 2);
        const float floating=ShownTop(info,0.f),attached=ShownTop(info,1.f);
        keyframes.clear();
        keyframes.reserve(trajectory.size());
        shapeFrames.clear();shapeFrames.reserve(trajectory.size());
        for (const auto& m : trajectory) {
            const float mix=std::clamp(m.x[5],0.f,1.f);
            const float shown=floating+(attached-floating)*mix;
            const float w = std::clamp(m.x[0], 1.f, CanvasWidth), h = std::clamp(m.x[1], 1.f, CanvasHeight);
            const float tucked = static_cast<float>(info.rcMonitor.top + Px(TuckedSliver)) - h * px;
            const float y = shown + (tucked - shown) * std::clamp(m.x[3], 0.f, 1.2f);
            IceMaterialKeyframe k{};
            k.lensX = (center - w * px / 2 - static_cast<float>(window.left)) / dipScale;
            k.lensY = (y - static_cast<float>(window.top)) / dipScale;
            k.lensWidth = w * scale;
            k.lensHeight = h * scale;
            k.opacity = std::clamp(m.x[2], 0.f, 1.f);
            k.cornerRadius = RadiusFor(h) * scale;
            keyframes.push_back(k);
            shapeFrames.push_back(mix);
        }
        return true;
    }
    // A settled tucked capsule keeps only its sliver bitmap. Its glass surface
    // is parked like a hidden window without tearing down the warm scene.
    bool Tucked() const {
        return !expanded && !animating && tuck.target>=1 && tuck.x>=.99f;
    }
    void SetGlassSuspended(bool suspended) {
        if (glassSuspended == suspended) return;
        glassSuspended = suspended;
        if (!hwnd) return;
        if (suspended) SetPropW(hwnd, lume::window_ids::GlassSuspendedProp, reinterpret_cast<HANDLE>(1));
        else RemovePropW(hwnd, lume::window_ids::GlassSuspendedProp);
    }
    // Glass follows the capsule's live size, radius and fade.
    void SubmitGlass() {
        if (!Glass() || !visible || suppressed) { DetachGlass(); return; }
        SetGlassSuspended(Tucked());
        if (glassSuspended) return;
        const float scale = static_cast<float>(CanvasDpi()) / static_cast<float>(dpi);
        IceMaterialParameters p{};
        p.size = sizeof(p);
        p.owner = hwnd;
        p.frosted = display.material == IslandMaterial::Frosted;
        p.opticalProfile = 5u; // One continuous capsule-to-attached outline.
        p.studioScope = lume::platform::windows::glass_scope::DynamicIsland;
        p.islandShape=std::clamp(shape.x,0.f,1.f);
        p.islandCompactScale = static_cast<float>(LayoutDpi(false)) / dpi;
        p.islandExpandedScale = static_cast<float>(LayoutDpi(true)) / dpi;
        p.lightForeground = 1;
        p.reducedMotion = Animations() ? 0u : 1u;
        p.cornerRadius = Radius() * scale;
        p.opacityEnabled = 1;
        p.opacity = std::clamp(presence.x, 0.f, 1.f);
        // Frosted glass disables interaction input in the material worker. Keep
        // a stable sentinel so pointer motion over the island cannot turn into
        // a stream of identical visual material updates while it is expanding.
        if (p.frosted) { p.contactX = -.62f; p.contactY = -.85f; }
        else MaterialContact(hwnd, width.x * scale, height.x * scale, dpi, p.contactX, p.contactY);
        const bool timeline = animating && trajectory.size() > 1 && p.reducedMotion == 0 &&
            (!keyframes.empty() || BuildKeyframes());
        if (timeline) {
            // Radius, opacity and shape are sampled from the immutable timeline
            // by the glass worker. Keep the scalar sentinel stable so frosted
            // glass does not wake that worker once per UI frame for values it
            // deliberately ignores.
            p.islandShape = 0;
            // Repeated unchanged while the motion runs; the glass plays it.
            const auto& k = keyframes.front();
            p.lensOverride = 2;
            p.lensX = k.lensX; p.lensY = k.lensY; p.lensWidth = k.lensWidth; p.lensHeight = k.lensHeight;
            p.opacity = k.opacity;
            p.cornerRadius = k.cornerRadius;
            p.timeline = keyframes.data();
            p.timelineCount = static_cast<std::uint32_t>(keyframes.size());
            p.timelineStepMs = TrajectoryStepMs;
            p.timelineStart = trajectoryStart;
            p.islandShapeTimeline=shapeFrames.data();
        }
        if (timeline && p.frosted && lastGlass.owner == p.owner &&
            lastGlass.timeline == p.timeline && lastGlass.timelineCount == p.timelineCount &&
            lastGlass.timelineStepMs == p.timelineStepMs && lastGlass.timelineStart == p.timelineStart &&
            lastGlass.islandShapeTimeline == p.islandShapeTimeline) {
            return;
        }
        SubmitMaterial(glass, p, lastGlass);
    }
    void DetachGlass() {
        SetGlassSuspended(false);
        glass.Detach();
        lastGlass = {};
    }

    // --- Drawing -------------------------------------------------------------

    float Expansion() const {
        const float full=notificationDetail?PageHeight:ToolPage()?ToolHeight:
            page==IslandPage::History?HistoryHeight:page==IslandPage::Reminder?ReminderHeight:
            Workspace()&&page==IslandPage::Music?WorkspaceSize().height:ExpandedHeight;
        const float compact = CompactHeight * LayoutScale(false);
        return std::clamp((height.x - compact) / (full * LayoutScale(true) - compact), 0.f, 1.f);
    }
    void FadeImage(const std::shared_ptr<const WidgetBitmap>& image, WidgetRect r, float radius, float alpha) {
        if (alpha <= .01f) return;
        const bool transparentPane=Glass()||Acrylic();
        if (transparentPane && alpha < .5f) return;  // The material has no solid colour to fade into.
        if (image) canvas->ImageBitmap(image, r, alpha);
        else if (transparentPane) canvas->Rounded(r, radius, 0xffffff, .16f);
        else canvas->Rounded(r, radius, 0x2c2c30, 1);
        if (!transparentPane && alpha < .99f) canvas->Rounded(r, radius, 0x000000, 1 - alpha);  // Background is black.
    }
    void Bars(float x, float bottom, float span, int count, float barWidth, float gap, float alpha) {
        const auto& media = view.media;
        // Other players publish no spectrum: animate a gentle synthetic beat instead.
        const bool live = std::any_of(media.spectrum.begin(), media.spectrum.end(), [](float v) { return v > .01f; });
        const float time = static_cast<float>(GetTickCount64() % 100000) / 1000.f;
        for (int i = 0; i < count; ++i) {
            const auto index = static_cast<std::size_t>(i) * media.spectrum.size() / static_cast<std::size_t>(count);
            const float synthetic = .45f + .35f * std::sin(time * (6.1f + 1.7f * static_cast<float>(i)) + static_cast<float>(i) * 1.9f) *
                                               std::sin(time * 2.3f + static_cast<float>(i));
            float level = !media.playing ? .2f : live ? std::clamp(media.spectrum[index] * 1.1f + media.energy * .15f, .15f, 1.f)
                                                      : std::clamp(synthetic, .18f, 1.f);
            const float bar = std::max(barWidth, span * level);
            canvas->Rounded({x + static_cast<float>(i) * (barWidth + gap), bottom - bar - (span - bar) / 2, barWidth, bar},
                            barWidth / 2, accent, alpha * (media.playing ? 1.f : .45f));
        }
    }
    // ---- lyrics ----
    // The island picks the line from the playback position, carried forward
    // from the last snapshot while playing, so lines change on time between
    // the (up to one second apart) snapshots. A change rolls the lines up: the
    // old one slides out above as the new one rises from below. A line wider
    // than its space moves sideways with the singing, so its end shows by the
    // time it is sung. Repainted by the bars timer, every frame while rolling.
    ULONGLONG mediaAt = 0;  // when view.media arrived
    static constexpr float RollMilliseconds = 420;
    int lyricIndex = -1, lyricFrom = -1;
    const void* lyricSet = nullptr;
    ULONGLONG lyricChanged = 0;
    bool fastBars = false;
    bool PositionKnown() const {
        return view.media.positionKnown || (!view.media.percentage && view.media.app.empty() && view.media.duration > 0);
    }
    double Position() const {
        const auto& media = view.media;
        double position = media.position;
        if (media.playing && !media.percentage && PositionKnown() && std::isfinite(media.playbackRate) && media.playbackRate>0)
            position += static_cast<double>(GetTickCount64() - mediaAt) / 1000 * media.playbackRate;
        return media.duration > 0 ? std::min(position, media.duration) : position;
    }
    // The line containing position; -1 before the first line and in gaps
    // more than three seconds past a line end.
    int CueAt(double position) const {
        const auto& cues = *view.media.lyrics;
        int index = -1;
        for (int i = 0; i < static_cast<int>(cues.size()); ++i) { if (cues[i].start > position + .05) break; index = i; }
        if (index < 0 || cues[index].text.empty() || position > cues[index].end + 3) return -1;
        return index;
    }
    void TrackLyric() {
        const void* set = view.media.lyrics.get();
        const int index = set ? CueAt(Position()) : -1;
        if (set != lyricSet) { lyricSet = set; lyricIndex = index; lyricFrom = -1; lyricChanged = 0; return; }
        if (index != lyricIndex) { lyricFrom = lyricIndex; lyricIndex = index; lyricChanged = GetTickCount64(); }
    }
    bool Rolling() const { return lyricChanged && GetTickCount64() - lyricChanged < static_cast<ULONGLONG>(RollMilliseconds); }
    float Roll() const {
        if (!Rolling()) return 1;
        const float t = std::clamp(static_cast<float>(GetTickCount64() - lyricChanged) / RollMilliseconds, 0.f, 1.f);
        return 1 - (1 - t) * (1 - t) * (1 - t);  // ease out
    }
    bool ShowLyric() {
        if (!view.media.playing || !view.media.lyrics) return false;
        TrackLyric();
        return lyricIndex >= 0 || (Rolling() && lyricFrom >= 0);
    }
    // One cue in a row: moved sideways by singing progress when too wide.
    void CueLine(int index, WidgetRect area, float size, std::uint32_t rgb, float alpha, bool current) {
        if (index < 0 || alpha <= .01f) return;
        const auto& cues = *view.media.lyrics;
        if (index >= static_cast<int>(cues.size())) return;
        const auto& cue = cues[index];
        const float textWidth = canvas->MeasureText(cue.text, size, WidgetTextWeight::Medium);
        if (textWidth <= area.width) {
            canvas->Text(cue.text, area, size, rgb, alpha, WidgetTextWeight::Medium);
            return;
        }
        float offset = 0;
        if (current) {
            const double length = std::max(1.0, cue.end - cue.start);
            const double progress = std::clamp((Position() - cue.start - .4) / (length * .85), 0.0, 1.0);
            offset = static_cast<float>(progress) * (textWidth - area.width + 12);
        }
        canvas->ScrollText(cue.text, area, size, offset, rgb, alpha);
    }
    // The current line in area, rolling up from the previous one. With next,
    // the following line shows dimmer in the row below and rolls up with it.
    void Lyric(WidgetRect area, float size, std::uint32_t rgb, float alpha, const WidgetRect* next = nullptr) {
        const float roll = Roll(), rise = area.height + 4;
        const float bottom = next ? next->y + next->height : area.y + area.height;
        if (canvas->PushClip({area.x, area.y - 2, area.width, bottom - area.y + 4})) {
            if (roll < 1) CueLine(lyricFrom, {area.x, area.y - rise * roll, area.width, area.height}, size, rgb, alpha * (1 - roll), false);
            const float from = next ? next->y - area.y : rise;
            CueLine(lyricIndex, {area.x, area.y + from * (1 - roll), area.width, area.height}, size, rgb,
                    alpha * (next ? .45f + .55f * roll : roll), true);
            if (next && lyricIndex >= 0)
                CueLine(lyricIndex + 1, {next->x, next->y + (next->height + 4) * (1 - roll), next->width, next->height}, size * .92f,
                        rgb, alpha * .42f * roll, false);
            canvas->PopClip();
        }
        // Smooth rolling: repaint every frame while lines move.
        if (!hwnd) return;
        if (Rolling() && !fastBars) { fastBars = true; SetTimer(hwnd, BarsTimer, 16, nullptr); }
        else if (!Rolling() && fastBars) { fastBars = false; Pulse(); }
    }
    void Compact(float w, float h, float alpha) {
        if(alpha<=.01f)return;
        if(!CompactPlaybackShown()&&HasCompactWidgets()){
            const float inset=12+dynamic_island::IslandShoulder(h)*std::clamp(shape.x,0.f,1.f);
            const bool single=display.compactWidgetsOnly&&
                (display.leftWidget==dynamic_island::CompactWidget::None||
                 display.rightWidget==dynamic_island::CompactWidget::None);
            if(single){
                const auto widget=display.leftWidget!=dynamic_island::CompactWidget::None?display.leftWidget:display.rightWidget;
                DrawCompact(*canvas,widget,{inset,1,w-inset*2,h-2},compactData,weather,performanceSample,
                    view.english,alpha,false,true);
            }else{
                DrawCompact(*canvas,display.leftWidget,{inset,1,98,h-2},compactData,weather,performanceSample,view.english,alpha);
                DrawCompact(*canvas,display.rightWidget,{w-inset-98,1,98,h-2},compactData,weather,performanceSample,view.english,alpha,true);
            }
            return;
        }
        if (!CompactMedia()) return;
        // The shoulders belong to the outline, outside the compact content lane.
        const float attached=std::clamp(shape.x,0.f,1.f),inset=dynamic_island::IslandShoulder(h)*attached;
        const float art = h - 12, pad = (h - art) / 2;
        FadeImage(cover, {pad + 2 + inset, pad, art, art}, art * .3f, alpha);
        const float barsWidth = 4 * 3 + 3 * 2.5f;
        const float barsLeft=w-inset-pad-4-barsWidth;
        if(attached>.01f) {
            // Five short upright bars stay centered and readable even when paused.
            const auto& media=view.media;
            const bool live=std::any_of(media.spectrum.begin(),media.spectrum.end(),[](float v){return v>.01f;});
            const float time=static_cast<float>(GetTickCount64()%100000)/1000.f;
            for(int i=0;i<5;++i) {
                const float resting=.35f+.45f*(1-std::abs(static_cast<float>(i)-2)/2);
                const auto sample=static_cast<std::size_t>(i)*(media.spectrum.size()-1)/4;
                const float level=!media.playing?resting:live?std::clamp(media.spectrum[sample]+media.energy*.12f,0.f,1.f):
                    std::clamp(resting+.22f*std::sin(time*(4.5f+static_cast<float>(i))+.9f*static_cast<float>(i)),0.f,1.f);
                const float bar=5+11*level;
                canvas->Rounded({barsLeft+static_cast<float>(i)*4.25f,(h-bar)/2,2.5f,bar},1.f,
                                accent,alpha*attached*(media.playing?.82f:.66f));
            }
        }
        if(attached<.99f)Bars(barsLeft,h-pad,art*.82f,4,3,2.5f,alpha*(1-attached));
        const float left = pad + art + 10 + inset, right = w - inset - pad - barsWidth - 12;
        if (ShowLyric()) Lyric({left, (h - 18) / 2, right - left, 18}, 12, 0xffffff, .92f * alpha);
        else canvas->Text(FitWeightedText(*canvas, view.media.title, right - left, 12, WidgetTextWeight::Medium), {left, (h - 18) / 2, right - left, 18},
                     12, 0xffffff, .86f * alpha, WidgetTextWeight::Medium);
    }
    bool MediaEnabled(int hit) const {
        const auto& media=view.media;
        if(!media.available)return false;
        switch(hit) {
        case 1:return media.canPrevious;
        case 2:return media.canToggle;
        case 3:return media.canNext;
        case SeekHit:return seek&&media.canSeek&&media.positionKnown&&media.duration>0;
        default:return false;
        }
    }
    void Timeline(WidgetRect bar,float alpha,bool compactCard) {
        const float cy=bar.y+bar.height/2;
        seekBand={bar.x,cy-10,bar.width,20};
        const auto duration=view.media.duration;
        const double position=pressed==SeekHit?seekPreview:std::max(0.,Position());
        const float label=compactCard?34.f:42.f,size=compactCard?9.5f:11.f,opacity=alpha*(compactCard?.34f:.6f);
        const auto [elapsed, remaining]=TimelineLabels(view.media.percentage,PositionKnown(),position,duration);
        if(!PositionKnown()){
            if(duration>0&&!view.media.percentage)canvas->Text(remaining,{bar.x,cy-8,bar.width,16},size,
                0xffffff,opacity,WidgetTextWeight::Normal,WidgetTextAlign::Center);
            return;
        }
        canvas->Text(elapsed,{bar.x-label-4,cy-8,label,16},size,0xffffff,opacity);
        if(duration<=0)return;
        canvas->Text(remaining,
            {bar.x+bar.width+4,cy-8,label,16},size,0xffffff,opacity,WidgetTextWeight::Normal,WidgetTextAlign::Right);
        const float filled=bar.width*static_cast<float>(std::clamp(position/duration,0.,1.));
        canvas->Rounded(bar,bar.height/2,0xffffff,(compactCard?.16f:.22f)*alpha);
        if(filled>0)canvas->Rounded({bar.x,bar.y,filled,bar.height},bar.height/2,0xffffff,.92f*alpha);
        if((hoverHit==SeekHit||pressed==SeekHit)&&MediaEnabled(SeekHit))
            canvas->Ellipse({bar.x+filled-4,cy-4,8,8},0xffffff,alpha);
    }
    void MapTimeline(float scale,float x,float y) {
        seekBand={seekBand.x*scale+x,seekBand.y*scale+y,seekBand.width*scale,seekBand.height*scale};
    }
    void Control(int id, float cx, float cy, float alpha, float k=1.f) {
        // On glass a dark grey disc read as a black hole: lighten it like the
        // other hover highlights; on the black capsule it stays a soft grey.
        if (!MediaEnabled(id)) alpha*=.3f;
        else if (hoverHit == id) {
            if (Glass()||Acrylic()) canvas->Rounded({cx-20*k,cy-18*k,40*k,36*k},18*k,0xffffff,.14f*alpha);
            else canvas->Rounded({cx-20*k,cy-18*k,40*k,36*k},18*k,0x2c2c2e,alpha);
        }
        if (id == 2) {
            if (view.media.playing) {
                canvas->Rounded({cx-7*k,cy-10*k,5*k,20*k},2*k,0xffffff,alpha);
                canvas->Rounded({cx+2*k,cy-10*k,5*k,20*k},2*k,0xffffff,alpha);
            } else Triangle(*canvas,cx+k,cy,18*k,22*k,false,alpha);
            return;
        }
        const bool left = id == 1;
        Triangle(*canvas,cx-(left?6.f:-6.f)*k,cy,10*k,15*k,left,alpha);
        Triangle(*canvas,cx+(left?6.f:-6.f)*k,cy,10*k,15*k,left,alpha);
    }
    void Expanded(float w, float alpha) {
        if (alpha <= .01f) return;
        if (!HasMedia()) {
            canvas->Text(view.english ? L"Nothing playing" : L"暂无播放内容", {18, 54, w - 36, 24}, 16,
                         0xffffff, .88f * alpha, WidgetTextWeight::Semibold, WidgetTextAlign::Center);
            canvas->Text(view.english ? L"Play music to see controls and lyrics" : L"播放音乐后显示控制与歌词", {18, 84, w - 36, 20}, 12,
                         0xa1a1a6, alpha, WidgetTextWeight::Normal, WidgetTextAlign::Center);
            return;
        }
        const auto& media = view.media;
        FadeImage(cover, {18, 18, 58, 58}, 12, alpha);
        const float textWidth = w - 88 - 52;
        canvas->Text(FitWeightedText(*canvas, media.title, textWidth, 15, WidgetTextWeight::Semibold), {88, 22, textWidth, 22}, 15,
                     0xffffff, alpha, WidgetTextWeight::Semibold);
        const WidgetRect below{88, 66, textWidth, 18};
        if (ShowLyric()) Lyric({88, 46, textWidth, 20}, 12.5f, 0xe5e5ea, alpha, &below);
        else canvas->Text(FitWeightedText(*canvas, media.artist, textWidth, 12.5f, WidgetTextWeight::Normal), {88, 46, textWidth, 20}, 12.5f,
                     0xa1a1a6, alpha);
        Bars(w - 18 - 5 * 3 - 4 * 2.5f, 58, 26, 5, 3, 2.5f, alpha);
        Timeline({64,95,w-128,4},alpha,false);
        const float cx = w / 2;
        Control(1, cx - 72, 128, alpha);
        Control(2, cx, 128, alpha);
        Control(3, cx + 72, 128, alpha);
    }
    std::size_t FileColumns(float w) const {return static_cast<std::size_t>(std::max(1.f,std::floor((w-36)/68))); }
    std::vector<std::string> ToolIds(bool clipboard) const {
        std::vector<std::string> ids;
        if(clipboard)for(const auto& entry:tools->history)ids.push_back(std::to_string(entry->id));
        else for(const auto& path:tools->files)ids.push_back(text::Utf8(path));
        return ids;
    }
    organizer::Collection ToolCollection(bool clipboard) const {
        organizer::Collection collection;collection.id=clipboard?"island-clipboard":"island-files";
        collection.layout=clipboard?organizer::Layout::List:organizer::Layout::Icons;
        for(const auto& id:ToolIds(clipboard)){organizer::Item item;item.id=id;collection.items.push_back(std::move(item));}
        return collection;
    }
    OrganizerLayout ToolLayout(const organizer::Collection& collection,float w,float h,bool usePreview) const {
        OrganizerLayout layout;layout.viewport={14,35,w-28,h-65};
        const bool clipboard=collection.layout==organizer::Layout::List;
        const auto shown=clipboard?5:FileColumns(w),offset=clipboard?clipboardOffset:fileOffset;
        const auto& order=toolInteraction.Preview();
        const float cell=(w-36)/static_cast<float>(shown);
        for(std::size_t slot=0;slot<shown&&offset+slot<collection.items.size();++slot){
            auto index=offset+slot;
            if(usePreview&&order.size()==collection.items.size()){
                const auto found=std::find_if(collection.items.begin(),collection.items.end(),[&](const auto& item){return item.id==order[index];});
                if(found==collection.items.end())continue;
                index=static_cast<std::size_t>(found-collection.items.begin());
            }
            layout.cells.push_back({index,clipboard?WidgetRect{14,35+static_cast<float>(slot)*24,w-30,22}:
                WidgetRect{18+static_cast<float>(slot)*cell,35,cell-4,94}});
        }
        return layout;
    }
    OrganizerPoint ToolPoint(LPARAM l) const {
        const float scale=96.f/static_cast<float>(CanvasDpi());
        return {GET_X_LPARAM(l)*scale-viewSlide,GET_Y_LPARAM(l)*scale};
    }
    void CancelToolDrag() {
        if(!toolInteraction.Dragging())return;
        toolInteraction.EndDrag();toolInteraction.Clear();toolPointer.reset();toolPrimary.clear();toolDragOrigin.clear();
        pressed=-1;hoverHit=-1;
        if(hwnd&&GetCapture()==hwnd)ReleaseCapture();
    }
    bool BeginToolDrag(LPARAM l) {
        const bool clipboard=page==IslandPage::Clipboard;
        const int first=clipboard?ClipboardItemFirst:3100;
        if(!ToolPage()||pressed<first||pressed>=first+static_cast<int>(clipboard?tools->history.size():tools->files.size()))return false;
        const auto found=std::find_if(toolHits.begin(),toolHits.end(),[&](const auto& hit){return hit.action==pressed;});
        if(found==toolHits.end())return false;
        toolDragOrigin=ToolIds(clipboard);toolPrimary=toolDragOrigin[static_cast<std::size_t>(pressed-first)];
        toolInteraction.Clear();
        if(!toolInteraction.BeginDrag(toolDragOrigin,toolPrimary))return false;
        toolDragPage=page;toolPointer=ToolPoint(l);
        const auto start=ToolPoint(MAKELPARAM(pressPoint.x,pressPoint.y));
        toolDragOffset={start.x-found->rect.x+viewSlide,start.y-found->rect.y};
        copiedHit=-1;KillTimer(hwnd,CopyFeedbackTimer);KillTimer(hwnd,CollapseTimer);toolScrollAt=Seconds();
        return true;
    }
    void PreviewToolDrag() {
        if(!toolInteraction.Dragging()||!toolPointer)return;
        const bool clipboard=toolDragPage==IslandPage::Clipboard;
        if(page!=toolDragPage||ToolIds(clipboard)!=toolDragOrigin){CancelToolDrag();return;}
        const auto collection=ToolCollection(clipboard);
        const auto layout=ToolLayout(collection,width.x,height.x,false);
        const auto point=*toolPointer;
        if(!Inside(layout.viewport,point.x,point.y))return;
        std::vector<OrganizerCell> targets;
        for(const auto& cell:layout.cells){
            if(collection.items[cell.index].id==toolPrimary){
                if(Inside(cell.bounds,point.x,point.y))return;
            }else targets.push_back(cell);
        }
        std::size_t slot=targets.size();float closest=1e30f;
        for(std::size_t i=0;i<targets.size();++i){
            const auto r=targets[i].bounds;
            const float dx=point.x-r.x-r.width/2,dy=point.y-r.y-r.height/2;
            const float distance=dx*dx+dy*dy;
            if(distance<closest){closest=distance;slot=i;}
        }
        if(!targets.empty()){
            const auto last=targets.back().bounds;
            if(clipboard?point.y>=last.y+last.height:point.x>=last.x+last.width)slot=targets.size();
        }
        // With a scrolled viewport, its last visible item is followed by the
        // next hidden item, rather than by the end of the whole collection.
        std::optional<std::string> before;
        if(slot<targets.size())before=collection.items[targets[slot].index].id;
        else if(!layout.cells.empty()){
            const auto next=layout.cells.back().index+1;
            if(next<collection.items.size())before=collection.items[next].id;
        }
        toolInteraction.MoveBefore(before);
    }
    int ToolScrollDirection() const {
        if(!toolInteraction.Dragging()||!toolPointer||page!=toolDragPage)return 0;
        const bool clipboard=page==IslandPage::Clipboard;
        const auto count=clipboard?tools->history.size():tools->files.size(),shown=clipboard?5:FileColumns(width.x);
        const auto offset=clipboard?clipboardOffset:fileOffset;
        const auto p=*toolPointer;
        if(clipboard){
            if(p.x<14||p.x>width.x-14)return 0;
            if(p.y>=30&&p.y<47&&offset)return -1;
            if(p.y>143&&p.y<height.x-27&&offset+shown<count)return 1;
        }else if(p.y>=35&&p.y<129){
            if(p.x>=0&&p.x<32&&offset)return -1;
            if(p.x>width.x-32&&p.x<width.x&&offset+shown<count)return 1;
        }
        return 0;
    }
    void EndToolDrag(bool commit) {
        if(!toolInteraction.Dragging())return;
        const bool clipboard=toolDragPage==IslandPage::Clipboard;
        const auto ids=ToolIds(clipboard),order=toolInteraction.Preview();
        const bool changed=commit&&ids==toolDragOrigin&&ids!=order&&order.size()==ids.size();
        if(changed){
            if(clipboard){const auto original=tools->history;
                for(std::size_t i=0;i<order.size();++i)tools->history[i]=original[static_cast<std::size_t>(std::find(ids.begin(),ids.end(),order[i])-ids.begin())];
            }else{const auto original=tools->files;
                for(std::size_t i=0;i<order.size();++i)tools->files[i]=original[static_cast<std::size_t>(std::find(ids.begin(),ids.end(),order[i])-ids.begin())];
            }
        }
        CancelToolDrag();
        if(changed)NotifyTools();
        Activity();if(hwnd)Place();
    }
    void DragStagedOutside() {
        const auto ids=ToolIds(false);
        const auto found=std::find(ids.begin(),ids.end(),toolPrimary);
        if(found==ids.end()){EndToolDrag(false);return;}
        const auto path=tools->files[static_cast<std::size_t>(found-ids.begin())];
        EndToolDrag(false);
        draggingFile=true;KillTimer(hwnd,CollapseTimer);
        const auto effect=DragPathsOutWithEffect(hwnd,{path},DROPEFFECT_COPY|DROPEFFECT_MOVE|DROPEFFECT_LINK);
        draggingFile=false;
        if((effect&DROPEFFECT_MOVE)||GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){
            const auto held=std::find(tools->files.begin(),tools->files.end(),path);
            if(held!=tools->files.end())RemoveStaged(static_cast<std::size_t>(held-tools->files.begin()));
        }
        if(hwnd){Hover(false);Activity();Animate();}
    }
    void DrawToolDelete(WidgetRect r,int hit,float alpha) {
        auto& c=*canvas;const bool hot=hoverHit==hit;
        if(hot)c.Rounded(r,5,0xffffff,.085f*alpha);
        const float cx=r.x+r.width/2,cy=r.y+r.height/2,ink=(hot?.92f:.38f)*alpha;
        c.Line(cx-5,cy-3,cx+5,cy-3,0xffffff,ink,1.1f);
        c.Line(cx-2,cy-5,cx+2,cy-5,0xffffff,ink,1.1f);
        c.Line(cx-4,cy-1,cx-3.2f,cy+5,0xffffff,ink,1.1f);
        c.Line(cx+4,cy-1,cx+3.2f,cy+5,0xffffff,ink,1.1f);
        c.Line(cx-3.2f,cy+5,cx+3.2f,cy+5,0xffffff,ink,1.1f);
        c.Line(cx-1.3f,cy-1,cx-1.3f,cy+3,0xffffff,ink,.8f);
        c.Line(cx+1.3f,cy-1,cx+1.3f,cy+3,0xffffff,ink,.8f);
    }
    void ToolsView(float w,float h,float alpha);
    // --- Calendar module ---------------------------------------------------------
    static constexpr std::uint32_t CalendarRed=0xff453a;
    static constexpr double MonthSeconds=.34,DaySeconds=.32,HoverSeconds=.14,PillSeconds=.2;
    void EnsureCalendar();
    void ResetCalendar();
    static float Progress(double start,double seconds);
    bool CalendarAnimating() const;
    double StartCalendarMotion();
    void ShiftCalendarMonth(int step);
    void SelectCalendarDay(calendar::Date day);
    void CalendarToday();
    // Soft round pill with optional dimmed suffix; returns its width.
    float CalendarTag(float x,float y,const std::wstring& label,const std::wstring& suffix,bool hot,float alpha);
    void WeatherGlyph(float x,float y,float alpha);
    std::wstring CalendarWeekday(calendar::Date d) const;
    static int CalendarKey(calendar::Date d);
    const CalendarInfo& CachedCalendarInfo(calendar::Date d);
    std::pair<std::wstring, bool> CalendarMark(calendar::Date d);
    void CalendarDayPane(calendar::Date d,float x,float y,float paneWidth,float alpha);
    void CalendarHeader(int year,int month,float x,float y,float alpha);
    float CalendarHoverAlpha(int id) const;
    void CalendarGrid(int year,int month,WidgetRect area,float alpha,bool interactive);
    void CalendarCard(WidgetRect card,float alpha);
    void EnsureTodoRows();
    // Today's to-dos, in the spirit of a Reminders widget: a header with a
    // completion ring, a clipped, scrollable list and a quiet "new" pill.
    // Completed rows sink below open ones and are struck out.
    void TodoCard(WidgetRect card,float alpha);
    bool ClockFlipShown()const;
    void StopClockFlip();
    void TickClockFlip();
    void ClockCard(WidgetRect card,float alpha);
    void HorizontalCountdownCard(WidgetRect card,float alpha);
    void CountdownCard(WidgetRect card,float alpha);
    static int WorkspaceEditAction(dynamic_island::ExpandedWidget widget);
    static bool Inside(WidgetRect rect,float x,float y);
    void VinylCard(WidgetRect card,float alpha);
    void WorkspaceView(float w,float,float alpha,float reveal=1.f);
    void VoiceBars(float x, float cy, float alpha, bool wide = false);
    void NoticeView(float w, float h, float alpha);
    float NotificationViewportHeight() const;
    void NotificationDetailView(float w, float h, float alpha);
    void OpenNotificationDetail();
    bool ShowNotice(const std::string& id, const std::wstring& title, const std::wstring& time, std::function<void()> shown);
    const char* NotificationBlockReason() const;
    bool NotificationsAllowed() const;
    void SyncNoticeLayer();
    void ArmNotice();
    void PresentNotice(bool present);
    bool ShowNotification(const IslandNotification& value);
    void ClearNotifications();
    void DismissNotice(bool all = false);
    std::vector<IslandPage> Pages() const;
    void Dots(float w, float h, float alpha);
    float HistoryScrollLimit() const;
    const IslandHistoryEntry* HistoryEntry(std::uint64_t id) const;
    void SetHistoryDetail(std::uint64_t id);
    float HistoryDetailLimit() const;
    void DrawHistoryIcon(const IslandHistoryEntry& entry, float x, float y, float alpha);
    void HistoryDetailView(const IslandHistoryEntry& entry, float w, float h, float alpha);
    void DrawHistoryScroll(const WidgetRect& viewport, float w, float limit, float scroll, float alpha);
    void HistoryView(float w, float h, float alpha);
    // Reminders shown this session, with their live todo state: complete one
    // with its circle, open it in the calendar by clicking the row.
    void ReminderPage(float w, float, float alpha);
    void SetPage(IslandPage next, int direction = 0) {
        if((next==IslandPage::Clipboard&&!tools->clipboardEnabled)||(next==IslandPage::Files&&!tools->stashEnabled))next=IslandPage::Music;
        if (next == page) return;
        CancelMediaPress();
        CancelToolDrag();
        copiedHit=-1;
        homeSelectedExplicitly=next==IslandPage::Music;
        if (!direction) {
            const auto pages = Pages();
            const auto from = std::find(pages.begin(), pages.end(), page), to = std::find(pages.begin(), pages.end(), next);
            direction = to >= from ? 1 : -1;
        }
        pageDirection = direction;
        page = next;
        hoverHit = -1;
        SetHistoryDetail(0);
        if (next == IslandPage::History) historyScroll = 0;
        pageFade.Snap(0);
        pageFade.target = 1;
        Animate();
    }
    void Wheel(int delta,bool horizontal=false,LPARAM position=0) {
        if(!delta||pressed==SeekHit)return;
        if (notificationDetail) {
            const float limit = std::max(0.f, notificationContentHeight - NotificationViewportHeight());
            notificationScroll = std::clamp(notificationScroll - static_cast<float>(delta) * 42.f / WHEEL_DELTA, 0.f, limit);
            if (!animating) Place();
            return;
        }
        if (notice && notice->transient && !notice->activate) { OpenNotificationDetail(); return; }
        POINT local{GET_X_LPARAM(position),GET_Y_LPARAM(position)};
        ScreenToClient(hwnd,&local);
        const float scale=96.f/static_cast<float>(CanvasDpi());
        if (expanded && page == IslandPage::History && !horizontal && local.y * scale >= HistoryTop) {
            auto& scroll = historyDetail ? historyDetailScroll : historyScroll;
            const float limit = historyDetail ? HistoryDetailLimit() : HistoryScrollLimit();
            scroll = std::clamp(scroll - static_cast<float>(delta) * 48.f / WHEEL_DELTA, 0.f, limit);
            hoverHit = -1;
            pressed = -1;
            if (!animating) Place();
            return;
        }
        const bool overToolContents=Inside({14,35,width.x-28,height.x-65},local.x*scale,local.y*scale);
        if(expanded&&ToolPage()&&!horizontal&&(overToolContents||toolInteraction.Dragging())){
            const bool files=page==IslandPage::Files;
            auto& offset=files?fileOffset:clipboardOffset;
            const auto size=files?tools->files.size():tools->history.size();
            const auto shown=files?FileColumns(width.target):5;
            const auto limit=size>shown?size-shown:0;
            if(limit||toolInteraction.Dragging()){
                if(delta<0)offset=std::min(limit,offset+1);
                else if(delta>0&&offset)--offset;
                hoverHit=-1;
                if(!toolInteraction.Dragging())toolMotion.Reset();
                PreviewToolDrag();
                if(!animating)Place();
                return;
            }
        }
        if(expanded&&page==IslandPage::Music&&Workspace()&&!horizontal){
            using W=dynamic_island::ExpandedWidget;
            const float pointerX=local.x*scale,pointerY=local.y*scale;
            const auto todo=std::find_if(workspaceWidgets.begin(),workspaceWidgets.end(),[&](const auto& item){
                return item.widget==W::Todos&&Inside(item.rect,pointerX,pointerY);
            });
            if(todo!=workspaceWidgets.end()){
                EnsureTodoRows();
                if(todoRows.size()>4){
                    const float limit=std::max(0.f,static_cast<float>(todoRows.size())*TodoRowHeight-(TodoListBottom-TodoListTop));
                    const float next=std::clamp(todoScroll-static_cast<float>(delta)*36.f/WHEEL_DELTA,0.f,limit);
                    if(next!=todoScroll){todoScroll=next;hoverHit=-1;pressed=-1;if(!animating)Place();}
                    // Consume gestures over an overflowing task card even at
                    // either edge, so they cannot turn into page navigation.
                    return;
                }
            }
        }
        // Over the calendar the wheel turns months; one step per gesture burst.
        if(!horizontal&&expanded&&Workspace()&&local.y*scale>=WorkspaceTop&&
           hoverHit>CalendarDayHit&&hoverHit<=CalendarAreaHit){
            const double now=Seconds();
            if(now-calendarWheelAt>=.28){
                calendarWheelAt=now;
                if(display.calendarStyle==IslandCalendarStyle::ChineseAlmanac){
                    EnsureCalendar();
                    if(const auto next=calendar::AddDays(calendarSelected,delta<0?1:-1);next&&next->year>=1900&&next->year<=2100)
                        SelectCalendarDay(*next);
                }else ShiftCalendarMonth(delta<0?1:-1);
            }
            return;
        }
        const auto pages = Pages();
        if (pages.empty()) return;
        if (!expanded) {
            // The compact capsule always opens its default components view.
            page = pages.front();
            Expand(true);
            return;
        }
        auto it = std::find(pages.begin(), pages.end(), page);
        const auto index = it == pages.end() ? 0 : static_cast<std::ptrdiff_t>(it - pages.begin());
        const auto count = static_cast<std::ptrdiff_t>(pages.size());
        SetPage(pages[static_cast<std::size_t>(((index + (delta < 0 ? 1 : -1)) % count + count) % count)], delta < 0 ? 1 : -1);
    }
    bool Draw(const POINT* screenOrigin=nullptr, int liveWidth=0) {
        seekBand={};
        const float w = liveWidth ? static_cast<float>(liveWidth)*96.f/CanvasDpi() :
            std::clamp(width.x, 1.f, CanvasWidth);
        const float h = std::clamp(height.x, 1.f, CanvasHeight);
        drawnWidth = w;
        drawnHeight = h;
        if(display.compactCanvas){
            // Size once per transition, not once per spring frame. During a
            // collapse keep the old surface until its final small frame.
            const bool settled=!expanded&&!notificationDetail&&width.Settled()&&height.Settled();
            const float reserveWidth=notice?432.f:CompactCanvasWidth;
            const float reserveHeight=notice?80.f:CompactCanvasHeight;
            if(settled){
                canvasWidth=reserveWidth;
                canvasHeight=reserveHeight;
            }else{
                canvasWidth=std::max({canvasWidth,reserveWidth,std::ceil(width.target*1.25f)});
                canvasHeight=std::max({canvasHeight,reserveHeight,std::ceil(height.target*1.25f)});
            }
            if(w>canvasWidth)canvasWidth=std::ceil(w*1.1f);
            if(h>canvasHeight)canvasHeight=std::ceil(h*1.1f);
            canvasWidth=std::min(canvasWidth,CanvasWidth);
            canvasHeight=std::min(canvasHeight,CanvasHeight);
            if(settled&&bitmap.pixels.capacity()>static_cast<std::size_t>(Px(canvasWidth))*Px(canvasHeight)*2){
                bitmap={};
                shapeMask.Reset();
            }
        }else if(!expanded&&width.Settled()&&height.Settled()){
            canvasWidth=480;canvasHeight=260;
        }
        if(!display.compactCanvas&&expanded&&!notificationDetail){
            const float contentWidth=ToolPage()?ToolPanelWidth():
                page==IslandPage::History?ToolPanelWidth(HistoryWidth):
                page==IslandPage::Reminder?PageWidth:Workspace()?WorkspaceSize().width:ExpandedWidth;
            const float contentHeight=ToolPage()?ToolHeight:
                page==IslandPage::History?HistoryHeight:
                page==IslandPage::Reminder?ReminderHeight:Workspace()?WorkspaceSize().height:ExpandedHeight;
            canvasWidth=std::max(canvasWidth,std::min(CanvasWidth,std::ceil(contentWidth*1.18f)));
            canvasHeight=std::max(canvasHeight,std::min(CanvasHeight,std::ceil(contentHeight*1.18f)));
        }
        if (!canvas->Begin(std::max(canvasWidth,w),canvasHeight,CanvasDpi())) return false;
        if (view.media.artwork != coverKey) {
            coverKey = view.media.artwork;
            cover = DecodeArtwork(coverKey);
            accent = Accent(cover);
        }
        const float e = Expansion();
        const float radius = Radius();
        if (Glass()) {
            // Tint both glass materials below the content, fading to the live
            // backdrop. One alpha step keeps the lower rim clickable.
            canvas->VerticalShade({0,0,w,h},shape.x>0||display.lightOutline?0:radius,
                {.96f,.89f,.74f,.56f,1.f/255});
        } else if (Acrylic()) {
            const float paneRadius=shape.x>0||display.lightOutline?0:radius; // FinishShape applies the final outline.
            canvas->Rounded({0,0,w,h},paneRadius,0x000000,1.f/255);
            if(hwnd&&screenOrigin)PaintAcrylic(*canvas,hwnd,glass_scope::DynamicIsland,{0,0,w,h},paneRadius,screenOrigin,0,CanvasDpi());
        } else if (shape.x>0 || display.lightOutline) {
            canvas->Rounded({0,0,w,h},0,0x000000,1.f);
        } else {
            canvas->Rounded({0, 0, w, h}, radius, 0x2a2a2e, 1);
            canvas->Rounded({.75f, .75f, w - 1.5f, h - 1.5f}, radius - .75f, 0x000000, 1);
        }
        if(copyFeedback){
            const float opacity=std::clamp(1-std::abs(h-34)/30,0.f,1.f);
            const float cy=h/2;
            canvas->Line(21,cy,25,cy+4,Green,opacity,1.8f);
            canvas->Line(25,cy+4,32,cy-5,Green,opacity,1.8f);
            canvas->Text(view.english?L"Copied":L"已拷贝",{w-98,cy-10,77,20},12,0xffffff,opacity,
                WidgetTextWeight::Medium,WidgetTextAlign::Right);
            return FinishShape();
        }
        if (notificationDetail && notice) {
            const float detailAlpha = std::clamp((h - NoticeHeight) / (PageHeight - NoticeHeight), 0.f, 1.f);
            NoticeView(w, h, 1 - detailAlpha);
            NotificationDetailView(w, h, detailAlpha);
            return FinishShape();
        }
        if (notice && !expanded) { NoticeView(w, h, std::clamp((h - CompactHeight) / (NoticeHeight - CompactHeight), 0.f, 1.f)); return FinishShape(); }
        // A tucked island exposes only its empty edge, never artwork or lyrics.
        const float revealed=1-std::clamp(tuck.x*1.4f,0.f,1.f);
        const float compactAlpha=std::clamp(1 - e * 3, 0.f, 1.f)*revealed;
        if(compactAlpha>.01f && CompactMedia() && !sampleRendering) {
            const float scale=LayoutScale(false);
            // Hover expands the shell; the artwork must not jump to the new
            // hover target before the first animation frame arrives.
            constexpr float cw=CompactWidth, ch=CompactHeight;
            canvas->PushClip({0,0,w,h});
            canvas->Scale(scale);
            canvas->Offset(CenterOffset(w,cw,false)/scale,0);
            Compact(cw,ch,compactAlpha);
            canvas->Scale(1);canvas->Offset(0,0);
            canvas->PopClip();
        } else Compact(w,h,compactAlpha);
        const float openingReveal=std::clamp((e-.55f)/.45f,0.f,1.f);
        // The shell may overshoot and contract again. Content reveals once;
        // reusing that oscillation as opacity made dark print pulse on paper.
        if(page==IslandPage::Music)workspaceReveal=expanded?std::max(workspaceReveal,openingReveal):std::min(workspaceReveal,openingReveal);
        else workspaceReveal=openingReveal;
        const float content = workspaceReveal * std::clamp(pageFade.x, 0.f, 1.f)*revealed;
        // The new page slides in sideways while it fades in.
        const float slide = (1 - std::clamp(pageFade.x, 0.f, 1.f)) * 56 * static_cast<float>(pageDirection);
        canvas->PushClip({0, 0, w, h});
        const float contentTop=WorkspaceTop*LayoutScale(true);
        canvas->PushClip({0,contentTop,w,std::max(0.f,h-contentTop)});
        viewSlide = slide;
        canvas->Offset(slide, 0);
        switch (page) {
        case IslandPage::Music: if(Workspace())WorkspaceView(w,h,content,workspaceReveal*revealed);
            else {
                // Keep artwork, text and transport controls anchored while the
                // surrounding capsule springs past its final width.
                const float scale=LayoutScale(true);
                canvas->Scale(scale);
                const float left=slide+CenterOffset(w,ExpandedWidth,true);
                canvas->Offset(left/scale,WorkspaceTop-18);
                Expanded(ExpandedWidth,content);
                MapTimeline(scale,left,(WorkspaceTop-18)*scale);
                canvas->Scale(1);canvas->Offset(slide,0);
            }
            break;
        case IslandPage::Reminder: ReminderPage(w, h, content); break;
        case IslandPage::History: HistoryView(w, h, content); break;
        case IslandPage::Clipboard: case IslandPage::Files: ToolsView(w,h,content); break;
        }
        canvas->Offset(0, 0);
        canvas->PopClip();
        canvas->PopClip();
        // The top-left navigation remains a transparent hit area (see Hit),
        // without drawing its former icons or active-page underline.
        if (e > .9f) Dots(w, h, content);
        return FinishShape();
    }

    bool FinishShape() {
        if(!canvas->Finish(bitmap))return false;
        const auto scale=static_cast<float>(CanvasDpi())/96.f;
        if(shape.x<=0&&!display.lightOutline)return true;
        const float w=drawnWidth*scale,h=drawnHeight*scale;
        const float radius=Radius()*scale,mix=std::clamp(shape.x,0.f,1.f);
        return shapeMask.Apply(bitmap,w,h,radius,mix,scale*ShapeScale(drawnHeight),display.lightOutline);
    }

    // --- Fullscreen and games ------------------------------------------------

    // Returns true when an exclusive fullscreen game, a presentation, or a
    // window covering this monitor is in front. QUNS_BUSY alone is not used: it
    // also reports fullscreen windows on other monitors.
    bool FullscreenInFront() const {
        RECT area{}; MONITORINFO monitorInfo{sizeof(monitorInfo)};
        if (ReadMonitor(monitorInfo)) area = monitorInfo.rcMonitor;
        else if (hwnd) GetWindowRect(hwnd, &area);
        return window_layer::balancedIdle || window_layer::ProtectedOnDisplays(area,window_layer::ReadContext(),display.hideFullscreen)||window_layer::Suppressed(hwnd);
    }
    void CheckForeground() {
        const bool hasNotifications = (notice && notice->transient) ||
            std::any_of(queued.begin(), queued.end(), [](const Notice& item) { return item.transient; });
        if (hasNotifications && !NotificationsAllowed()) ClearNotifications();
        const bool next = FullscreenInFront();
        if (next == suppressed) {
            if (!next && visible && hwnd) {
                // An external hide/minimize can leave our intended visibility
                // unchanged. Repair the native window on the existing beat.
                Show(true);
            }
            return;
        }
        suppressed = next;
        if (suppressed) CancelMediaPress();
        if (suppressed) { copyFeedback=false;copiedHit=-1;PresentNotice(false); expanded = hoverExpanded = notificationDetail = false; notice.reset(); queued.clear(); SyncNoticeLayer(); WatchOutside(false); SyncPerformance(); Settle(); }  // Leave at once, no animation over a game.
        else Animate();
        Pulse();
    }
    static void CALLBACK ForegroundEvent(HWINEVENTHOOK hook, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
        for(const auto current:instances)
            if(current->foregroundHook==hook&&current->hwnd)PostMessageW(current->hwnd,ForegroundMessage,0,0);
    }

    // --- Lifecycle -----------------------------------------------------------

    bool Start(const widget::Preferences& next, const IslandDisplay& options) {
        prefs = next;
        if(display!=options)CancelMediaPress();
        if (hwnd && display.topmost!=options.topmost) Stop();
        const bool popupChanged = display.autoPopupEnabled != options.autoPopupEnabled;
        if(display.scalePercent!=options.scalePercent||display.expandedSize!=options.expandedSize||
           display.topOffsetDip!=options.topOffsetDip||display.size!=options.size)trajectory.clear();
        display = options;
        todoCacheValid = false;
        calendarInfo.clear();
        if (hwnd) {
            if (popupChanged) ReconcileAutoPopup();
            window_layer::ConfigureIsland(hwnd,AboveApplications(),transientLayer || display.hideFullscreen);
            SyncFileIcons();
            CheckForeground();Animate();return true;
        }
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance = instance;
        wc.lpfnWndProc = Procedure;
        wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        wc.lpszClassName = ClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        expanded = hoverExpanded = hovered = visible = false;
        if(display.compactCanvas){canvasWidth=CompactCanvasWidth;canvasHeight=CompactCanvasHeight;}
        InvalidateDisplayTiming();
        const DWORD style = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (display.topmost ? WS_EX_TOPMOST : 0);
        MONITORINFO target{sizeof(target)};
        ReadMonitor(target);
        hwnd = CreateWindowExW(style, ClassName, L"Lume", WS_POPUP,
            target.rcWork.left+(target.rcWork.right-target.rcWork.left)/2,target.rcWork.top,1,1,nullptr,nullptr,instance,this);
        if (!hwnd) return false;
        if(!window_layer::Register(hwnd,window_layer::Kind::Island,nullptr,display.topmost,display.hideFullscreen)){Stop();return false;}
        lastClipboardSequence=GetClipboardSequenceNumber();
        fileIconTarget=hwnd;
        compactData.files=static_cast<unsigned>(tools->files.size());
        dpi = GetDpiForWindow(hwnd);
        if (!dpi) dpi = 96;
        SyncFileIcons();
        canvas = std::make_unique<WidgetCanvas>();
        RefreshTools(false);
        if (!display.topmost) SetPropW(hwnd, lume::window_ids::DesktopWidgetProp, reinterpret_cast<HANDLE>(1));
        if (!SetTimer(hwnd, TickTimer, 1000, nullptr)) { Stop(); return false; }
        instances.push_back(this);
        foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundEvent, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        suppressed = FullscreenInFront();
        Targets();
        width.Snap(width.target);
        height.Snap(height.target);
        shape.Snap(shape.target);
        presence.Snap(0);
        tuck.Snap(0);
        Activity();
        Animate();
        return true;
    }
    bool ContentShown() const {
        return visible && !Tucked() && !suppressed && !window_layer::balancedIdle && window_layer::ContentVisible(hwnd);
    }
    bool WidgetsShown() const {
        return !copyFeedback && !notificationDetail && (expanded ? page==IslandPage::Music : !notice) && ContentShown();
    }
    // A live picker shows all readings. A one-frame preview has no subscription.
    void SyncPerformance() {
        if(!animating||expanded){
            using W=dynamic_island::ExpandedWidget;
            const bool cards=expanded&&WidgetsShown();
            desktopCards.Retain(cards&&DesktopClockStyle(display.clockStyle)&&
                dynamic_island::HasExpandedWidget(display.expandedWidgets,W::Clock),
                cards&&DesktopCalendarStyle(display.calendarStyle)&&
                dynamic_island::HasExpandedWidget(display.expandedWidgets,W::CalendarWeather));
        }
        auto demand=preview ? PerformanceDemand::All() : ReadoutsFor(display,expanded).performance;
        if (!preview && (!hwnd || (!demand.Any() && !ReadoutsFor(display,!expanded).performance.Any()))) {
            performanceTarget=nullptr;
            if (performance.Running()) performance.Stop();
            performanceSample.reset();sampleFresh=false;
            return;
        }
        if (!preview && (!WidgetsShown() || (!expanded && CompactPlaybackShown()))) demand={};
        performanceTarget=demand.Any() ? hwnd : nullptr;
        performance.SetDemand(demand);
        if (demand.Any() && !performance.Running()) performance.Start();
    }
    bool SyncDate() {
        const auto& time=compactData.time;
        const calendar::Date date{time.wYear,time.wMonth,time.wDay};
        if (date==today) return false;
        today=date;
        todoCacheValid=false;
        todoScroll=0;
        calendarInfo.clear();
        return true;
    }
    // The visible sampler supplies the one-second beat when present. Keep the
    // timer as a fallback if a provider stalls, including the stale -> N/A edge.
    bool RefreshReadouts(bool timer=false) {
        if (!WidgetsShown() || (!expanded && CompactPlaybackShown())) return false;
        const auto use=ReadoutsFor(display,expanded);
        if (timer && use.performance.Any() && performanceSample &&
            GetTickCount64()-performanceSample->monotonicMillis<1200) return false;
        const auto before=compactData;
        compactData.Refresh(use.power,use.disk);
        compactData.files=static_cast<unsigned>(tools->files.size());
        const auto& time=compactData.time;
        bool changed=SyncDate();
        const bool minute=time.wHour!=before.time.wHour || time.wMinute!=before.time.wMinute;
        if (use.minutes && minute) changed=true;
        if (use.seconds && (minute || time.wSecond!=before.time.wSecond)) changed=true;
        if (use.power && (compactData.battery!=before.battery || compactData.plugged!=before.plugged ||
            compactData.charging!=before.charging || compactData.hasBattery!=before.hasBattery)) changed=true;
        if (use.disk && compactData.disk!=before.disk) changed=true;
        if (compactData.files!=before.files) changed=true;
        if (ClockFlipShown()) TickClockFlip();
        if (!use.performance.Any()) return changed;

        const auto previous=performanceSample;
        performanceSample=performance.Latest();
        const bool fresh=CompactSampleFresh(performanceSample);
        if (!expanded && fresh!=sampleFresh) changed=true;
        sampleFresh=fresh;
        if (!performanceSample || !previous) return changed || previous.has_value()!=performanceSample.has_value();
        if (use.performance.cpu && previous->cpu!=performanceSample->cpu) changed=true;
        if (use.performance.memory && previous->memory!=performanceSample->memory) changed=true;
        if (use.performance.gpu && previous->gpu!=performanceSample->gpu) changed=true;
        if (!changed && use.performance.network) {
            const auto rate=[&](const auto& sample) {
                return ReadCompact(dynamic_island::CompactWidget::Network,compactData,weather,sample,view.english);
            };
            const auto oldRate=rate(previous), newRate=rate(performanceSample);
            changed=oldRate.text!=newRate.text || oldRate.secondary!=newRate.secondary;
        }
        return changed;
    }
    void Stop() {
        CancelMediaPress();
        CancelToolDrag();toolMotion.Reset();toolMotionAt=0;
        if(hwnd)RemovePropW(hwnd,lume::window_ids::FileDropProp);
        fileDrop.Detach();
        fileDropAttached=false;
        draggingFile=false;
        fileDragOver=false;fileArrivalAt=-1;arrivingFiles.clear();stagedCount=0;clipboardRetries=0;
        copyFeedback=false;copiedHit=-1;
        automaticActiveUntil=0;quietClipboardSequence=0;
        fileIconTarget=nullptr;fileIcons.Stop();
        ClearNotifications();
        notificationDetail = false;
        notificationScroll = notificationContentHeight = 0;
        SetHistoryDetail(0);
        expanded = false;
        // Join before destroying the HWND; late posted messages are ignored.
        performanceTarget = nullptr;
        performance.Stop();
        performanceSample.reset();
        sampleFresh=false;
        contentRequested=false;
        StopClock();
        clock.Pause();
        clockRunning=false;
        InvalidateDisplayTiming();
        WatchOutside(false);
        DetachGlass();
        if (foregroundHook) { UnhookWinEvent(foregroundHook); foregroundHook = nullptr; }
        instances.erase(std::remove(instances.begin(),instances.end(),this),instances.end());
        if (hwnd) {
            const auto old = hwnd;
            if(clipboardListening)RemoveClipboardFormatListener(old);
            clipboardListening=false;
            hwnd = nullptr;
            if (GetCapture() == old) ReleaseCapture();
            DestroyWindow(old);
        }
        surface.Release();
        shapeMask.Reset();
        canvas.reset();
        desktopCards.Retain(false,false);
        vinylMotion=false;vinylAt=0;vinyl=VinylAnimator{};
        preview.reset();
        notificationIcons.Clear();
        notificationDisplayStatus.clear();
        bitmap = {};
        canvasWidth=480;canvasHeight=260;
        expanded = hoverExpanded = hovered = visible = false;
        pressed = hoverHit = -1;
    }
    static LRESULT CALLBACK OutsideProc(int code, WPARAM w, LPARAM l) {
        if (code == HC_ACTION &&
            (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN)) {
            const POINT point = reinterpret_cast<const MSLLHOOKSTRUCT*>(l)->pt;
            for(const auto current:instances){
                RECT rect{};
                if(current->watchingOutside&&current->hwnd&&!current->menuOpen&&GetWindowRect(current->hwnd,&rect)&&!PtInRect(&rect,point))
                    PostMessageW(current->hwnd,OutsideMessage,0,0);
            }
        }
        return CallNextHookEx(nullptr, code, w, l);
    }
    // The hook exists only while the panel is open and is removed as soon as it
    // collapses, so normal use (and games, which force a collapse) never pay for it.
    void WatchOutside(bool watch) {
        watchingOutside=watch;
        if (watch && !outsideHook) outsideHook = SetWindowsHookExW(WH_MOUSE_LL, OutsideProc, instance, 0);
        if (!watch && outsideHook&&std::none_of(instances.begin(),instances.end(),[](const auto current){return current->watchingOutside;})) {
            UnhookWindowsHookEx(outsideHook);outsideHook=nullptr;
        }
    }
    void Expand(bool next, bool byHover = false) {
        if(!next){CancelMediaPress();CancelToolDrag();}
        if (!next && notificationDetail) { DismissNotice(); return; }
        if (next && notice && notice->transient && !notice->activate && !notificationDetail) { OpenNotificationDetail(); return; }
        if (!hwnd || expanded == next) return;
        if(next&&copyFeedback&&tools->clipboardEnabled){page=IslandPage::Clipboard;homeSelectedExplicitly=false;}
        copyFeedback=false;copiedHit=-1;KillTimer(hwnd,CopyFeedbackTimer);SyncNoticeLayer();
        if(!next)SetHistoryDetail(0);
        StopClockFlip();GetLocalTime(&compactData.time);clockFlip.Observe(compactData.time,GetTickCount64(),false);
        if (next && notice && notice->transient && !notificationDetail) ClearNotifications();
        const auto oldDpi=CanvasDpi();
        expanded = next;
        const auto nextDpi=CanvasDpi();
        if(oldDpi!=nextDpi){
            // Keep the current animated bounds in physical pixels as the
            // panel's new scale takes effect. The target remains in layout DIP.
            const float ratio=static_cast<float>(oldDpi)/nextDpi;
            width.x*=ratio;width.v*=ratio;height.x*=ratio;height.v*=ratio;
            trajectory.clear();
            SyncFileIcons();
        }
        if (next) {
            SyncDate();  // A tucked island may have slept through midnight.
            ResetCalendar();
            const auto pages = Pages();
            if (pages.empty()) { expanded = false; return; }
            if (std::find(pages.begin(),pages.end(),page)==pages.end()) page=pages.front();
            pageFade.Snap(1);
        } else {page = IslandPage::Music;homeSelectedExplicitly=false;}
        hoverExpanded = next && byHover;
        WatchOutside(next);
        if (!next) Activity(LeaveDelay, false);
        KillTimer(hwnd, CollapseTimer);
        Animate();
        if (act) act(dynamic_island::Action::ExpansionChanged);
    }

    // --- Input -----------------------------------------------------------------

    bool PressedMedia() const { return pressed>=1&&pressed<=SeekHit; }
    void CancelMediaPress() {
        if(!PressedMedia())return;
        pressed=hoverHit=-1;
        if(hwnd&&GetCapture()==hwnd)ReleaseCapture();
    }
    double SeekPosition(LPARAM l) const {
        if(seekBand.width<=0)return 0;
        const float x=GET_X_LPARAM(l)*96.f/static_cast<float>(CanvasDpi());
        return view.media.duration*std::clamp((x-seekBand.x)/seekBand.width,0.f,1.f);
    }
    void PreviewSeek(LPARAM l) {
        if(GetCapture()!=hwnd||!MediaEnabled(SeekHit)||seekBand.width<=0||(GetAsyncKeyState(VK_ESCAPE)&0x8000))
            CancelMediaPress();
        else seekPreview=SeekPosition(l);
        if(!animating)Place();
    }
    void FinishSeek(LPARAM l) {
        const bool commit=GetCapture()==hwnd&&expanded&&WidgetsShown()&&MediaEnabled(SeekHit)&&
            seekBand.width>0&&!(GetAsyncKeyState(VK_ESCAPE)&0x8000);
        const auto session=view.media.session;
        const auto id=view.media.id;
        const double seconds=SeekPosition(l);
        pressed=-1;
        hoverHit=Hit(l);
        if(GetCapture()==hwnd)ReleaseCapture();
        if(commit)seek(session,id,seconds);
        if(!animating)Place();
    }
    int Hit(LPARAM l) const {
        const float scale = 96.f / static_cast<float>(CanvasDpi());
        const float x = static_cast<float>(GET_X_LPARAM(l)) * scale, y = static_cast<float>(GET_Y_LPARAM(l)) * scale;
        if (x < 0 || x >= drawnWidth || y < 0 || y >= drawnHeight) return -1;
        if(dynamic_island::MorphShapeDistance(x,y,drawnWidth,drawnHeight,Radius(),shape.x,ShapeScale(drawnHeight))>0)return -1;
        if(copyFeedback)return 299;
        if (notice && !expanded) return 400;
        if(!expanded && !CompactPlaybackShown()){
            if(display.compactWidgetsOnly&&HasCompactWidgets()&&
               (display.leftWidget==dynamic_island::CompactWidget::None||
                display.rightWidget==dynamic_island::CompactWidget::None))
                return display.leftWidget==dynamic_island::CompactWidget::None?601:600;
            if(display.leftWidget!=dynamic_island::CompactWidget::None&&x<120)return 600;
            if(display.rightWidget!=dynamic_island::CompactWidget::None&&x>width.x-120)return 601;
        }
        if (notificationDetail) {
            if (Expansion() < .9f) return 412;
            if (y >= 18 && y < 44 && x >= width.x - 42 && x < width.x - 16) return 410;
            return 412;
        }
        if (!expanded || Expansion() < .9f) return 0;
        if(y>=2&&y<29){
            if(x>=12&&x<40)return 150;
            float next=40;
            if(tools->clipboardEnabled){if(x>=next&&x<next+28)return 151;next+=28;}
            if(tools->stashEnabled){if(x>=next&&x<next+28)return 152;next+=28;}
            if(history&&x>=next&&x<next+28)return HistoryTabHit;
        }
        if (page == IslandPage::History) {
            if (historyDetail && Inside({16 + viewSlide, 34, 24, 24}, x, y)) return HistoryBackHit;
            for (std::size_t i = 0; i < historyActions.size(); ++i)
                if (Inside(historyActions[i].bounds, x, y)) return HistoryRowHit + static_cast<int>(i);
            return 299;
        }
        if (page == IslandPage::Reminder) {
            if (y >= 54 && y < 78 && x >= width.x - 76) return 540;
            for (std::size_t i = 0; i < reminderRows.size(); ++i) {
                const auto& r = reminderRows[i];
                if (y >= r.y && y < r.y + r.height && x >= r.x && x < r.x + r.width)
                    return (x < 48 ? 500 : 520) + static_cast<int>(i);
            }
            return 299;
        }
        if(ToolPage()){
            for(const auto& hit:toolHits)if(Inside(hit.rect,x,y))return hit.action;
            return 299;
        }
        // Match the whole thumb at either endpoint, including on a scaled
        // workspace card. A read-only bar must not toggle the island.
        if(seekBand.width>0&&y>=seekBand.y&&y<seekBand.y+seekBand.height&&
           x>=seekBand.x-8&&x<=seekBand.x+seekBand.width+8)return MediaEnabled(SeekHit)?SeekHit:-1;
        if(Workspace()){
            for(const auto& hit:workspaceHits)if(Inside(hit.rect,x,y))
                return hit.action>=1&&hit.action<=3&&!MediaEnabled(hit.action)?
                    (display.musicStyle==IslandMusicStyle::Vinyl?VinylAreaHit:-1):hit.action;
            for(const auto& hit:workspaceWidgets){const auto& r=hit.rect;
                if(editWidget&&hit.widget==dynamic_island::ExpandedWidget::Countdown&&Inside(r,x,y))return WorkspaceEditAction(hit.widget);
            }
            return 0;
        }
        if (!HasMedia()) return 0;
        const float localY=y-(WorkspaceTop-18);
        if (localY >= 110 && localY < 146) {
            const float cx = viewSlide + CenterOffset(drawnWidth,ExpandedWidth,true) + ExpandedWidth / 2;
            for(int id=1;id<=3;++id)
                if(std::abs(x-(cx+(id-2)*72.f))<22)return MediaEnabled(id)?id:-1;
        }
        return localY < 104 ? 0 : -1;
    }
    void RefreshTools(bool repaint=true) {
        CancelMediaPress();
        CancelToolDrag();toolMotion.Reset();pressed=hoverHit=-1;
        compactData.files=tools->stashEnabled?static_cast<unsigned>(tools->files.size()):0;
        clipboardOffset=std::min(clipboardOffset,tools->history.size()>5?tools->history.size()-5:0);
        if((page==IslandPage::Clipboard&&!tools->clipboardEnabled)||(page==IslandPage::Files&&!tools->stashEnabled)){
            page=IslandPage::Music;homeSelectedExplicitly=false;pageFade.Snap(1);SyncPerformance();
        }
        if(!hwnd)return;
        if(clipboardListening!=tools->clipboardEnabled){
            if(clipboardListening){RemoveClipboardFormatListener(hwnd);clipboardListening=false;}
            else clipboardListening=AddClipboardFormatListener(hwnd)!=FALSE;
            // Re-enabling starts with future copies, preserving the stored list.
            lastClipboardSequence=GetClipboardSequenceNumber();
        }
        if(!tools->clipboardEnabled){
            KillTimer(hwnd,ClipboardRetryTimer);clipboardRetries=0;
            copyFeedback=false;copiedHit=-1;KillTimer(hwnd,CopyFeedbackTimer);SyncNoticeLayer();
        }
        DragAcceptFiles(hwnd,tools->stashEnabled?TRUE:FALSE);
        // While the tray is on, icons dragged out of the organizer are taken too.
        if(tools->stashEnabled)SetPropW(hwnd,lume::window_ids::FileDropProp,reinterpret_cast<HANDLE>(1));
        else RemovePropW(hwnd,lume::window_ids::FileDropProp);
        if(!tools->stashEnabled){
            fileDrop.Detach();fileDropAttached=false;fileDragOver=false;fileDragCount=0;
        }else if(!fileDropAttached){
            fileDropAttached=fileDrop.Attach(hwnd,[this](const OrganizerDropFeedback& feedback){
                if(feedback.phase==OrganizerDropFeedback::Phase::Leave){
                    fileDragOver=false;fileDragCount=0;Hover(false);if(hwnd&&!animating)Place();return;
                }
                if(!tools->stashEnabled||!feedback.supported||draggingFile||suppressed||window_layer::Suppressed(hwnd))return;
                Hover(true);const bool changed=!fileDragOver;
                fileDragOver=true;fileDragCount=static_cast<unsigned>(feedback.count);OpenFileTray();
                if(changed)Animate();
            },[this](const std::vector<std::string>& paths,POINT){
                std::vector<std::wstring> wide;wide.reserve(std::min<std::size_t>(paths.size(),64));
                for(std::size_t i=0;i<paths.size()&&i<64;++i){auto converted=text::TryWide(paths[i]);if(converted)wide.push_back(std::move(*converted));}
                return StageFiles(wide);
            });
        }
        SyncFileIcons();
        if(repaint){Activity();Animate();}
    }
    void SyncFileIcons() {
        if(!fileIconTarget.load())return;
        fileIcons.SetPaths(tools->files,[this]{
            if(const auto target=fileIconTarget.load())PostMessageW(target,FileIconMessage,0,0);
        },OrganizerIconPixelsForDpi(CanvasDpi()));
    }
    void OpenFileTray() {
        if(!tools->stashEnabled)return;
        if(copyFeedback){copyFeedback=false;KillTimer(hwnd,CopyFeedbackTimer);SyncNoticeLayer();}
        if(notice&&notice->transient)ClearNotifications();
        if(!expanded)Expand(true);
        SetPage(IslandPage::Files);
    }
    bool StageFiles(const std::vector<std::wstring>& paths) {
        if(!tools->stashEnabled||!hwnd||suppressed||window_layer::Suppressed(hwnd))return false;
        bool accepted=false;
        arrivingFiles.clear();
        for(const auto& path:paths){
            if(path.empty()||path.size()>32760||GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)continue;
            const auto found=std::find_if(tools->files.begin(),tools->files.end(),[&](const auto& held){
                return CompareStringOrdinal(held.c_str(),-1,path.c_str(),-1,TRUE)==CSTR_EQUAL;
            });
            if(found==tools->files.end()){
                if(tools->files.size()>=32)continue;
                tools->files.push_back(path);
                arrivingFiles.push_back(path);
            }
            accepted=true;
        }
        if(!accepted)return false;
        compactData.files=static_cast<unsigned>(tools->files.size());fileOffset=0;
        if(!arrivingFiles.empty()){
            const auto columns=FileColumns(ToolPanelWidth());
            fileOffset=tools->files.size()>columns?tools->files.size()-columns:0;
        }
        fileDragOver=false;fileDragCount=0;stagedCount=static_cast<unsigned>(arrivingFiles.size());
        fileArrivalAt=stagedCount && Animations()?Seconds():-1;
        if(fileArrivalAt>=0)EnsureContentClock();
        if(stagedCount){
            SetTimer(hwnd,StageFeedbackTimer,1800,nullptr);
            SyncFileIcons();NotifyTools();
        }
        copiedHit=-1;OpenFileTray();Activity();Animate();return true;
    }
    void ShowCopyFeedback(int hit=-1) {
        if(!hwnd||suppressed||window_layer::Suppressed(hwnd))return;
        if(expanded)copiedHit=hit;
        else {
            if(!display.autoPopupEnabled||notice)return;
            copyFeedback=true;SyncNoticeLayer();
        }
        if(!SetTimer(hwnd,CopyFeedbackTimer,CopyFeedbackDurationMs,nullptr)){
            copyFeedback=false;copiedHit=-1;SyncNoticeLayer();return;
        }
        if(expanded)Activity(CopyFeedbackDurationMs,false);
        else AutomaticActivity(CopyFeedbackDurationMs,false);
        Animate();
    }
    void NotifyTools(bool save=true,DWORD clipboardSequence=0){
        CancelMediaPress();
        CancelToolDrag();pressed=-1;
        if(save)tools->Changed();
        for(const auto other:instances)if(other!=this&&other->tools==tools&&other->hwnd)
            PostMessageW(other->hwnd,ToolsChangedMessage,!save,static_cast<LPARAM>(clipboardSequence));
    }
    void RemoveStaged(std::size_t index){
        if(index>=tools->files.size())return;
        tools->files.erase(tools->files.begin()+static_cast<std::ptrdiff_t>(index));
        compactData.files=static_cast<unsigned>(tools->files.size());copiedHit=-1;stagedCount=0;
        SyncFileIcons();NotifyTools();Activity();Animate();
    }
    void OpenStaged(std::size_t index){
        if(index>=tools->files.size())return;
        const auto path=tools->files[index];
        if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){RemoveStaged(index);return;}
        if(tools->openFile)tools->openFile(path);else OpenOrganizerTarget(path);
    }
    void CaptureClipboardText() {
        if(!tools->clipboardEnabled||!clipboardListening||!hwnd)return;
        const auto sequence=GetClipboardSequenceNumber();
        if(sequence&&(sequence==lastClipboardSequence||sequence==tools->recordedSequence))return;
        if(sequence&&(sequence==selfCopySequence||sequence==tools->selfCopySequence)){lastClipboardSequence=sequence;return;}
        IslandClip clip;const auto read=ReadIslandClipboard(hwnd,clip);
        if(read==IslandClipboardRead::Busy){
            if(++clipboardRetries<=25)SetTimer(hwnd,ClipboardRetryTimer,80,nullptr);
            return;
        }
        KillTimer(hwnd,ClipboardRetryTimer);clipboardRetries=0;lastClipboardSequence=sequence;
        if(read==IslandClipboardRead::Excluded)return;
        const bool supported=read==IslandClipboardRead::Ready&&tools->Accepts(clip);
        if(supported&&tools->Remember(std::move(clip),sequence!=0)){
            tools->recordedSequence=sequence;
            clipboardOffset=0;NotifyTools(false,sequence);
            // A fresh copy is immediately actionable at the first row. Keep
            // reorder animation for user drags, without overlapping new rows.
            if(page==IslandPage::Clipboard)toolMotion.Reset();
        }
        copiedHit=-1;
        const bool previousSequence = quietClipboardSequence && sequence == quietClipboardSequence;
        if(display.autoPopupEnabled&&!previousSequence&&!expanded&&supported&&!notice&&NotificationsAllowed())ShowCopyFeedback();
        if(visible&&expanded&&page==IslandPage::Clipboard&&!animating)Place();
    }
    void CopyEntry(const IslandClip& clip,int hit=-1){
        if(!WriteIslandClipboard(hwnd,clip))return;
        selfCopySequence=tools->selfCopySequence=GetClipboardSequenceNumber();
        const auto copiedId=clip.id;
        if(copiedId && tools->MarkUsed(copiedId)) {
            NotifyTools(false,selfCopySequence);
            const auto& records=tools->history;
            const auto item=std::find_if(records.begin(),records.end(),[&](const auto& value){return value->id==copiedId;});
            if(item!=records.end())hit=ClipboardItemFirst+static_cast<int>(item-records.begin());
        }
        ShowCopyFeedback(hit);
    }
    void CopyFiles(const std::vector<std::wstring>& chosen,int hit=-1,DWORD effect=DROPEFFECT_COPY){
        IslandClip clip;clip.kind=IslandClip::Kind::Files;clip.files=chosen;clip.effect=effect;CopyEntry(clip,hit);
    }
    void StagedMenu(std::size_t index,POINT point){
        if(index>=tools->files.size())return;
        const std::vector<IceWidgetMenu::Action> actions{
            {view.english?L"Open":L"打开",1,true},
            {view.english?L"Copy":L"复制",2,true},
            {view.english?L"Cut":L"剪切",3,true},
            {view.english?L"Remove from tray":L"移出暂存",4,true}};
        menuOpen=true;KillTimer(hwnd,CollapseTimer);
        const auto chosen=IceWidgetMenu::ShowItems(hwnd,point,actions,true);
        menuOpen=false;
        if(index>=tools->files.size())return;
        if(chosen==1)OpenStaged(index);
        else if(chosen==2||chosen==3)CopyFiles({tools->files[index]},3100+static_cast<int>(index),chosen==3?DROPEFFECT_MOVE:DROPEFFECT_COPY);
        else if(chosen==4)RemoveStaged(index);
    }
    void FileMenu() {
        if(!tools->stashEnabled)return;
        POINT at{};GetCursorPos(&at);
        std::vector<IceWidgetMenu::Action> actions;
        actions.push_back({view.english?L"Copy all files":L"复制全部暂存文件",1,!tools->files.empty()});
        actions.push_back({view.english?L"Clear file tray":L"清空暂存（不删除文件）",2,!tools->files.empty()});
        for(std::size_t i=0;i<tools->files.size();++i)actions.push_back({std::filesystem::path(tools->files[i]).filename().wstring(),static_cast<UINT>(100+i),true});
        if(tools->files.empty())actions.push_back({view.english?L"Drop files onto the island":L"将文件拖到灵动岛即可暂存",0,false});
        menuOpen=true;const auto command=IceWidgetMenu::ShowItems(hwnd,at,actions);menuOpen=false;
        if(command==2){tools->files.clear();compactData.files=0;stagedCount=0;SyncFileIcons();NotifyTools();Activity();if(page==IslandPage::Files)Place();else Animate();return;}
        std::vector<std::wstring> chosen;
        if(command==1)chosen=tools->files;
        else if(command>=100&&command<100+tools->files.size())chosen.push_back(tools->files[command-100]);
        CopyFiles(chosen);
    }
    bool IsHistoryRowHit(int hit) const {
        return expanded && page == IslandPage::History && hit >= HistoryRowHit &&
               static_cast<std::size_t>(hit - HistoryRowHit) < historyActions.size();
    }
    void Click(int hit) {
        if(hit==VinylAreaHit)return;
        if(hit==299){
            if(copyFeedback&&tools->clipboardEnabled){page=IslandPage::Clipboard;homeSelectedExplicitly=false;pageFade.Snap(1);Expand(true);}
            return;
        }
        if(hit==150){SetPage(IslandPage::Music);return;}
        if(hit==151){SetPage(IslandPage::Clipboard);return;}
        if(hit==152){SetPage(IslandPage::Files);return;}
        if (hit == HistoryTabHit && history) {
            if (page == IslandPage::History && historyDetail) {
                SetHistoryDetail(0);
                Place();
            } else SetPage(IslandPage::History);
            return;
        }
        if (hit == HistoryBackHit && page == IslandPage::History && historyDetail) {
            SetHistoryDetail(0);
            Place();
            return;
        }
        if (IsHistoryRowHit(hit)) {
            const auto index = static_cast<std::size_t>(hit - HistoryRowHit);
            const auto action = historyActions[index];
            if (!HistoryEntry(action.id)) return;
            if (action.remove) {
                const auto remove = deleteHistoryEntry;
                if (remove) remove(action.id);
            } else {
                const auto open = openHistoryEntry;
                const HWND owner = hwnd;
                const bool navigated = open && open(action.id);
                if (reinterpret_cast<Impl*>(GetWindowLongPtrW(owner, GWLP_USERDATA)) != this) return;
                if (navigated) Expand(false);
                else if (expanded && page == IslandPage::History && HistoryEntry(action.id)) {
                    SetHistoryDetail(action.id);
                    Place();
                }
            }
            return;
        }
        if(hit==202){tools->history.clear();clipboardOffset=0;copiedHit=-1;NotifyTools();Place();return;}
        if(hit==203){tools->files.clear();fileOffset=0;compactData.files=0;stagedCount=0;SyncFileIcons();NotifyTools();Place();return;}
        if(hit==204){CopyFiles(tools->files,hit);return;}
        if(hit>=3200&&hit<3232){RemoveStaged(static_cast<std::size_t>(hit-3200));return;}
        if(hit>=ClipboardDeleteFirst&&hit<ClipboardDeleteFirst+static_cast<int>(IslandClipboardMaxLimit)){
            const auto index=static_cast<std::size_t>(hit-ClipboardDeleteFirst);
            if(index<tools->history.size()){
                tools->history.erase(tools->history.begin()+static_cast<std::ptrdiff_t>(index));
                copiedHit=-1;NotifyTools();Activity();Place();
            }
            return;
        }
        if(hit>=ClipboardItemFirst&&hit<ClipboardItemFirst+static_cast<int>(IslandClipboardMaxLimit)){
            const auto index=static_cast<std::size_t>(hit-ClipboardItemFirst);
            if(index<tools->history.size())CopyEntry(*tools->history[index],hit);
            return;
        }
        if(hit>=3100&&hit<3100+32){
            const auto index=static_cast<std::size_t>(hit-3100);
            OpenStaged(index);
            return;
        }
        if(hit>=WorkspaceEditFirst&&hit<WorkspaceEditFirst+7){
            if(editWidget)editWidget(static_cast<dynamic_island::ExpandedWidget>(hit-WorkspaceEditFirst),hwnd);
            return;
        }
        if(hit>CalendarDayHit&&hit<=CalendarDayHit+31){EnsureCalendar();SelectCalendarDay({calendarYear,calendarMonth,hit-CalendarDayHit});return;}
        if(hit==CalendarPrevHit||hit==CalendarNextHit){ShiftCalendarMonth(hit==CalendarNextHit?1:-1);return;}
        if(hit==CalendarTodayHit){CalendarToday();return;}
        if(hit==CalendarAreaHit)return;
        if(hit==720){if(todos.edit&&(!todos.writable||todos.writable()))todos.edit({},today);return;}
        if(hit==700||hit==701){if(act)act(hit==700?dynamic_island::Action::Focus:dynamic_island::Action::CancelFocus);return;}
        if(hit>=810&&hit<810+TodoVisibleHitSlots){
            const auto found=std::find_if(workspaceHits.begin(),workspaceHits.end(),[&](const auto& value){return value.action==hit;});
            if(found!=workspaceHits.end()&&found->todo&&todos.edit&&(!todos.writable||todos.writable()))todos.edit(found->todo->id,today);
            return;
        }
        if(hit>=800&&hit<800+TodoVisibleHitSlots){
            const auto found=std::find_if(workspaceHits.begin(),workspaceHits.end(),[&](const auto& value){return value.action==hit;});
            if(found==workspaceHits.end()||!found->todo||!todos.toggle||(todos.writable&&!todos.writable()))return;
            const auto id=found->todo->id;
            // Resolve the current task again; store notifications can replace a row.
            const auto rows=todos.forDay?todos.forDay(today):std::vector<IslandTodo>{};
            const auto task=std::find_if(rows.begin(),rows.end(),[&](const auto& value){return value.id==id;});
            if(task!=rows.end()){const auto current=*task;todos.toggle(current);Place();}
            return;
        }
        if(hit==600||hit==601){
            using W=dynamic_island::CompactWidget;
            const auto choice=hit==600?display.leftWidget:display.rightWidget;
            if(choice==W::Files){FileMenu();return;}
            // Readouts share the capsule's normal expand action. Opening a
            // settings manager requires the explicit context-menu command.
            Expand(!expanded);
            return;
        }
        if (hit == 400) {
            if (notice && notice->transient) {
                if (notice->activate) {
                    const auto activate = notice->activate;
                    DismissNotice();
                    activate();
                } else OpenNotificationDetail();
                return;
            }
            // The reminder page lists every reminder, including any still queued.
            DismissNotice(true);
            if (!reminders.empty()) {
                page = IslandPage::Reminder;
                pageFade.Snap(1);
                Expand(true);
            }
            return;
        }
        if (hit == 410) { DismissNotice(); return; }
        if (hit == 412) return;
        if (hit == 540) { reminders.clear(); Expand(false); Animate(); return; }
        if (hit >= 500 && hit < 520 + MaxReminders) {
            const auto index = static_cast<std::size_t>(hit >= 520 ? hit - 520 : hit - 500);
            if (index >= reminders.size()) return;
            const auto id = reminders[index].id;
            if (hit >= 520) { if (todos.openTask) todos.openTask(id); return; }
            if (const auto live = todos.find ? todos.find(id) : std::optional<IslandTodo>{}; live && todos.toggle) {
                todos.toggle(*live);
                Place();
            }
            return;
        }
        if (hit == 0) { Expand(!expanded); return; }
        if (!act || !MediaEnabled(hit)) return;
        using dynamic_island::Action;
        switch (hit) {
        case 1: act(Action::Previous); break;
        case 2: act(Action::Toggle); break;
        case 3: act(Action::Next); break;
        default: break;
        }
    }
    void Menu(POINT at,bool editCountdown) {
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return;
        menuOpen = true;
        KillTimer(hwnd, CollapseTimer);
        const bool frosted = display.material == IslandMaterial::Frosted, none = display.material == IslandMaterial::None;
        const UINT command = IceWidgetMenu::ShowIsland(hwnd, at, frosted, none, editCountdown, display.offersAcrylic, Acrylic());
        menuOpen = false;
        Gdiplus::GdiplusShutdown(token);
        using dynamic_island::Action;
        switch (command) {
        case 7: if (act) act(Action::MaterialNone); break;
        case 8: if (act) act(Action::MaterialLiquid); break;
        case 9: if (act) act(Action::MaterialFrosted); break;
        case IceWidgetMenu::AcrylicCommand: if (act) act(Action::MaterialAcrylic); break;
        case 11: if (act) act(Action::Settings); break;
        case 12: if(editWidget)editWidget(dynamic_island::ExpandedWidget::Countdown,hwnd);break;
        case 1: if (act) act(Action::Close); break;  // May stop this window.
        default:
            if (hwnd && expanded && !hovered) SetTimer(hwnd, CollapseTimer, 3500, nullptr);
            break;
        }
    }
    void SyncHoverExpansion() {
        if(!hwnd)return;
        KillTimer(hwnd,HoverTimer);
        if(display.hoverExpand&&hovered&&!expanded&&!suppressed&&!menuOpen&&(!notice||!notice->transient))
            SetTimer(hwnd,HoverTimer,SnapIslandHoverDelay(display.hoverDelayMs),nullptr);
    }
    void Hover(bool inside) {
        if(!inside&&(draggingFile||toolInteraction.Dragging()))return;
        if (inside == hovered) return;
        hovered = inside;
        if (inside) {
            KillTimer(hwnd, CollapseTimer);
            SyncHoverExpansion();
        } else {
            KillTimer(hwnd, HoverTimer);
            hoverHit = -1;
            // Collapse after leaving: quickly when opened by hover, otherwise after a pause.
            if (expanded) SetTimer(hwnd, CollapseTimer, hoverExpanded ? 450 : 3500, nullptr);
            Activity(LeaveDelay, false);
        }
        Animate();
    }

    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, w, l);
        if (message==window_layer::ContentVisibilityMessage()) {
            if(!self->ContentShown())self->CancelMediaPress();
            self->SyncPerformance();
            self->Pulse();
            // Media, language or weather may have changed under the covering window.
            if (self->ContentShown()) {
                self->RefreshReadouts();
                if (!self->animating) self->Place();
            }
            return 0;
        }
        if(message==desktop_level::Message()) {
            self->CheckForeground();
            if(!self->suppressed&&!window_layer::Suppressed(hwnd)) {
                self->Animate();
                if(!self->AboveApplications()&&IsWindowVisible(hwnd))desktop_level::Place(hwnd,false);
            }
            return 0;
        }
        if (!self->AboveApplications()) {
            if (message == WM_WINDOWPOSCHANGING) desktop_level::Changing(l);
        }
        switch (message) {
        case WM_DROPFILES: {
            const auto drop=reinterpret_cast<HDROP>(w);
            std::vector<std::wstring> paths;
            const UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);
            for(UINT i=0;i<count&&i<64;++i){
                const UINT length=DragQueryFileW(drop,i,nullptr,0);if(!length||length>32760)continue;
                std::wstring path(length+1,L'\0');DragQueryFileW(drop,i,path.data(),length+1);path.resize(length);
                paths.push_back(std::move(path));
            }
            DragFinish(drop);self->StageFiles(paths);return 0;
        }
        case WM_CANCELMODE:
            if(self->PressedMedia()){
                self->CancelMediaPress();
                if(!self->animating&&self->ContentShown())self->Place();
            }
            self->CancelToolDrag();
            if(window_layer::Suppressed(hwnd)) {
                self->suppressed=true;
                self->PresentNotice(false);
                self->copyFeedback=false;self->copiedHit=-1;self->notice.reset();self->queued.clear();self->SyncNoticeLayer();
                self->expanded=self->hoverExpanded=self->notificationDetail=false;self->WatchOutside(false);
                self->DetachGlass();self->clock.Pause();self->clockRunning=false;
                self->contentRequested=false;self->animating=false;
                self->SyncPerformance();
                ForgetAcrylicWindow(hwnd);
            }
            return 0;
        case ForegroundMessage: self->CheckForeground(); return 0;
        case PerformanceMessage:
            if (!self->performanceTarget.load()) return 0;  // a late sample after shutdown
            if (self->RefreshReadouts() && !self->animating) self->Place();
            return 0;
        case FileIconMessage:
            if(self->fileIconTarget.load()&&self->visible&&self->expanded&&self->page==IslandPage::Files&&!self->animating)self->Place();
            return 0;
        case ToolsChangedMessage: {
            self->copiedHit=-1;
            // Clipboard history is shared across displays. A refresh from a
            // peer must also respect the popup preference and quiet sequence.
            const bool quietCopy=w&&(!self->display.autoPopupEnabled||
                (self->quietClipboardSequence&&self->quietClipboardSequence==static_cast<DWORD>(l)));
            self->RefreshTools(!quietCopy);
            if(quietCopy)self->Animate();
            return 0;
        }
        case FrameMessage:
            if (!self->clock.Matches(w)) return 0;
            self->clock.Consumed();
            if (self->animating) self->Frame();
            self->ContentTick();
            return 0;
        case WM_MOUSEWHEEL: self->Wheel(GET_WHEEL_DELTA_WPARAM(w),false,l); return 0;
        // Tilting the wheel or swiping sideways on a touchpad: right moves to the next page.
        case WM_MOUSEHWHEEL: self->Wheel(-GET_WHEEL_DELTA_WPARAM(w),true,l); return 0;
        case OutsideMessage: if (!self->menuOpen) self->Expand(false); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_CLIPBOARDUPDATE:
            self->clipboardRetries=0;KillTimer(hwnd,ClipboardRetryTimer);self->CaptureClipboardText();return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_TIMER:
            switch (w) {
            case CopyFeedbackTimer:
                if(self->pressed==299&&GetCapture()==hwnd)return 0;
                KillTimer(hwnd,CopyFeedbackTimer);self->copyFeedback=false;self->copiedHit=-1;self->SyncNoticeLayer();self->Animate();return 0;
            case ClipboardRetryTimer:
                KillTimer(hwnd,ClipboardRetryTimer);self->CaptureClipboardText();return 0;
            case StageFeedbackTimer:
                KillTimer(hwnd,StageFeedbackTimer);self->stagedCount=0;
                if(self->expanded&&self->page==IslandPage::Files&&!self->animating)self->Place();return 0;
            case TickTimer:
                if (window_layer::balancedIdle) {
                    self->SyncPerformance();
                    if (self->act) self->act(dynamic_island::Action::Tick);
                    return 0;
                }
                self->CheckForeground();
                self->SyncPerformance();
                if (self->RefreshReadouts(true) && !self->animating) self->Place();
                // Other topmost windows may have covered the island.
                if (self->act) self->act(dynamic_island::Action::Tick);
                return 0;
            case AnimationTimer: self->Frame(); return 0;
            case BarsTimer:
                if (!self->BarsShown() && !self->vinylMotion) {
                    // Commit the final caption even when audio could not start.
                    if (self->notice && self->notice->voiceCaption && !self->animating && self->ContentShown()) self->Place();
                    KillTimer(hwnd, BarsTimer);
                }
                else if (!self->animating) self->Place();  // A running animation already redraws.
                // The vinyl card advances while drawing; re-evaluate once the
                // frame is out so a settled tonearm drops the fast timer.
                if (self->vinylMotion) self->Pulse();
                return 0;
            case HoverTimer:
                KillTimer(hwnd, HoverTimer);
                if (self->display.hoverExpand&&self->hovered&&!self->suppressed&&!self->menuOpen&&
                    (!self->notice||!self->notice->transient)) self->Expand(true, true);
                return 0;
            case CollapseTimer:
                if(self->pressed==SeekHit)return 0;
                KillTimer(hwnd, CollapseTimer);
                if (!self->hovered) self->Expand(false);
                return 0;
            case NoticeTimer:
                KillTimer(hwnd, NoticeTimer);
                if (self->hovered && self->notice) SetTimer(hwnd, NoticeTimer, 2500, nullptr);  // Keep the capsule while it is being read.
                else self->DismissNotice();
                return 0;
            case IdleTimer:
                KillTimer(hwnd, IdleTimer);
                self->SyncIdleTimer();
                self->Animate();
                return 0;
            default: break;
            }
            break;
        case WM_LBUTTONDOWN:
            self->pressed = self->Hit(l);
            self->pressPoint={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if (self->pressed >= 0) SetCapture(hwnd);
            if(self->pressed==SeekHit){
                self->seekDuration=self->view.media.duration;
                self->PreviewSeek(l);
            }
            return 0;
        case WM_MOUSEMOVE: {
            if(self->pressed==SeekHit){
                if(w&MK_LBUTTON){
                    SetCursor(LoadCursorW(nullptr,IDC_HAND));
                    self->PreviewSeek(l);
                }else{
                    self->CancelMediaPress();
                    if(!self->animating)self->Place();
                }
                return 0;
            }
            if((w&MK_LBUTTON)&&GetCapture()==hwnd&&
               ((self->pressed>=ClipboardItemFirst&&self->pressed<ClipboardItemFirst+static_cast<int>(IslandClipboardMaxLimit))||
                (self->pressed>=3100&&self->pressed<3132))&&
               (std::abs(GET_X_LPARAM(l)-self->pressPoint.x)>=GetSystemMetrics(SM_CXDRAG)||
                std::abs(GET_Y_LPARAM(l)-self->pressPoint.y)>=GetSystemMetrics(SM_CYDRAG))){
                if(!self->toolInteraction.Dragging())self->BeginToolDrag(l);
            }
            if(self->toolInteraction.Dragging()){
                if(!(w&MK_LBUTTON)){self->EndToolDrag(false);return 0;}
                self->toolPointer=self->ToolPoint(l);
                RECT client{};GetClientRect(hwnd,&client);
                const POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                if(self->toolDragPage==IslandPage::Files&&!PtInRect(&client,point)){
                    self->DragStagedOutside();return 0;
                }
                self->PreviewToolDrag();SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));
                if(!self->animating)self->Place();
                return 0;
            }
            self->Hover(true);
            const auto hit = self->Hit(l);
            SetCursor(LoadCursorW(nullptr,((hit>=1&&hit<=SeekHit)||hit==150||hit==151||hit==152||hit==HistoryTabHit||hit==HistoryBackHit||
                self->IsHistoryRowHit(hit)||
                (hit==400&&self->notice&&(self->notice->update||self->notice->activate))||
                hit==202||hit==203||hit==204||
                (hit>=3100&&hit<3232)||(hit>=ClipboardItemFirst&&hit<ClipboardItemFirst+static_cast<int>(IslandClipboardMaxLimit))||
                (hit>=ClipboardDeleteFirst&&hit<ClipboardDeleteFirst+static_cast<int>(IslandClipboardMaxLimit))||
                (hit>=WorkspaceEditFirst&&hit<WorkspaceEditFirst+7))?IDC_HAND:IDC_ARROW));
            if (self->hoverHit != hit) {
                self->hoverHit = hit;
                if (!self->animating) self->Place();
            } else if (!self->animating && self->display.material==IslandMaterial::Liquid) self->SubmitGlass();
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_MOUSELEAVE: self->Hover(false); return 0;
        case WM_LBUTTONUP: {
            if(self->pressed==SeekHit){self->FinishSeek(l);return 0;}
            if(self->toolInteraction.Dragging()){
                self->toolPointer=self->ToolPoint(l);self->PreviewToolDrag();
                const auto point=self->ToolPoint(l);
                self->EndToolDrag(Inside({14,35,self->width.x-28,self->height.x-65},point.x,point.y));
                return 0;
            }
            const auto hit = self->pressed;
            const bool clicked = GetCapture() == hwnd && hit >= 0 && self->Hit(l) == hit;
            self->pressed = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (clicked) self->Click(hit);
            return 0;
        }
        case WM_CAPTURECHANGED: {
            const bool dragging=self->pressed==SeekHit||self->toolInteraction.Dragging();self->CancelToolDrag();self->pressed=-1;
            if(dragging&&self->visible&&!self->animating)self->Place();return 0;
        }
        case WM_KEYDOWN:
            if(w==VK_ESCAPE&&self->PressedMedia()){
                self->CancelMediaPress();
                if(!self->animating)self->Place();
                return 0;
            }
            if(w==VK_ESCAPE&&self->toolInteraction.Dragging()){self->EndToolDrag(false);return 0;}
            break;
        case WM_CONTEXTMENU: return 0;
        case WM_RBUTTONUP: {
            if(self->PressedMedia()){self->CancelMediaPress();self->Place();return 0;}
            self->hoverHit = self->Hit(l);
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ClientToScreen(hwnd, &point);
            if(self->expanded&&self->page==IslandPage::Files&&self->hoverHit>=3100&&self->hoverHit<3132){
                self->StagedMenu(static_cast<std::size_t>(self->hoverHit-3100),point);return 0;
            }
            self->Menu(point,self->hoverHit==WorkspaceEditAction(dynamic_island::ExpandedWidget::Countdown));
            return 0;
        }
        case WM_DPICHANGED:
            self->CancelMediaPress();
            self->InvalidateDisplayTiming();
            self->trajectory.clear();
            self->dpi = HIWORD(w);
            self->SyncFileIcons();
            if(self->canvas)self->Animate();
            return 0;
        case WM_DISPLAYCHANGE:
            self->CancelMediaPress();
            self->InvalidateDisplayTiming();
            self->Place();
            return 0;
        case WM_SETTINGCHANGE:
            self->InvalidateDisplayTiming();
            if(w==SPI_SETCLIENTAREAANIMATION)self->Pulse();
            if(w==SPI_SETDESKWALLPAPER && self->Acrylic())InvalidateAcrylicWallpaper();
            break;
        case LumeAcrylicChangedMessage:
            if(self->Acrylic()&&!self->suppressed&&!self->animating)self->Place();
            return 0;
        case WM_CLOSE: if (self->act) self->act(dynamic_island::Action::Close); return 0;
        case WM_NCDESTROY:
            ForgetAcrylicWindow(hwnd);
            if (!self->display.topmost) desktop_level::Forget(hwnd);
            RemovePropW(hwnd, lume::window_ids::DesktopWidgetProp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (self->hwnd == hwnd) self->hwnd = nullptr;
            break;
        default: break;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
};

}  // namespace lume::platform::windows
