#pragma once
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/dock/launchpad_window.h"
#include "platform/windows/dock/launchpad_reveal.h"
#include "core/ui/motion.h"
#include "platform/windows/dock/dock_text.h"
#include "platform/windows/dock/dock_popup_bounds.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/fullscreen_overlay.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/dock/dock_spring.h"
#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/text_fit.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/organizer/organizer_drop_target.h"
#include "platform/windows/organizer/shell_drag.h"
#include "platform/windows/widget_ui/direct_write_edit.h"
#include "platform/windows/widget_ui/direct_write_text.h"
#include "platform/windows/widget_ui/ui_font.h"
#include <windowsx.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <array>
#include <map>
#include <numeric>
#include <utility>
#include "platform/windows/ui_stall_trace.h"
#include <cstdio>

// Internal definition shared by launchpad_window.cpp and launchpad_window_render.cpp.
namespace lume::platform::windows {
constexpr const wchar_t* ClassName = lume::window_ids::LaunchpadClass;
// The dragged item's own layered window, as the Dock's icon reorder uses.
constexpr const wchar_t* DragGhostClass = L"IceLaunchpadDragIcon";
constexpr UINT DesktopChanged = WM_APP + 0x7a1, PresentSearchMessage = WM_APP + 0x7a2, FrameMessage = WM_APP + 0x7a5;
constexpr UINT_PTR CaretTimer = 0x7a3, RefreshTimer = 0x7a4, SearchTimer = 0x7a7, IdleReleaseTimer = 0x7a8;
constexpr UINT IdleReleaseDelayMs = 1000;
// The live search field, whose first paint costs about a frame, takes over
// only once the opened panel has been still for a moment.
constexpr double SearchSettleSeconds = .12;
// The panel unfolds from the island's droplet (50% wide, 72% tall). Width and
// height share one spring, so its shape changes evenly and never wobbles, and
// it is damped just short of critical: no visible overshoot to pull back from.
// The fade keeps the island's fade spring (300/34).
constexpr float SpreadXOmega = 17, SpreadXZeta = .97f, SpreadYOmega = SpreadXOmega, SpreadYZeta = SpreadXZeta,
                FadeOmega = 17.32f, FadeZeta = .98f, DropletX = .5f, DropletY = .72f, CloseSpread = .92f,
                MaxSpread = 1.06f;  // headroom for the fixed-size animation canvas
constexpr float IconSize = 52, LabelSize = 12, LabelHeight = 18, DragThreshold = 6, EdgeBand = 32;
constexpr ULONGLONG EdgeDwellMs = 550;
constexpr auto PageSlideTime = std::chrono::milliseconds(200);
constexpr auto WheelFollowTime = std::chrono::milliseconds(45);
constexpr auto WheelIdleTime = std::chrono::milliseconds(90);
// Open: the panel unfolds from its centre while rising and fading in; close
// reverses it. Text, icons and panels share the same retained-frame scale.
constexpr float OpenOmega = 18, OpenZeta = .8f, CloseOmega = 30, CloseZeta = .9f, OpenDrop = 12;
constexpr float FullOpenOmega = 22.f, FullCloseOmega = 26.f, CloseCutoff = .02f;
constexpr auto BackdropFade = std::chrono::milliseconds(180);

template<class Action>
class ScopeExit {
public:
    explicit ScopeExit(Action action) : action_(std::move(action)) {}
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ~ScopeExit() { action_(); }
private:
    Action action_;
};
template<class Action> ScopeExit(Action) -> ScopeExit<Action>;

struct Dib {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    std::uint32_t* pixels = nullptr;
    Dib(int width, int height) {
        dc = CreateCompatibleDC(nullptr);
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap) { previous = SelectObject(dc, bitmap); pixels = static_cast<std::uint32_t*>(bits); }
    }
    ~Dib() { if (previous) SelectObject(dc, previous); if (bitmap) DeleteObject(bitmap); if (dc) DeleteDC(dc); }
    Dib(const Dib&) = delete;
    Dib& operator=(const Dib&) = delete;
};
inline bool Inside(const WidgetRect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height; }
inline bool InsideTile(WidgetRect cell, float icon, float x, float y) {
    const float top = cell.y + (cell.height - icon - LabelHeight - 6) / 2;
    return Inside({cell.x + (cell.width - icon) / 2 - 6, top - 5, icon + 12, icon + 10}, x, y) ||
           Inside({cell.x + 6, top + icon + 3, cell.width - 12, LabelHeight + 5}, x, y);
}
inline WidgetRect BlendRect(WidgetRect a, WidgetRect b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
            a.width + (b.width - a.width) * t, a.height + (b.height - a.height) * t};
}
inline WidgetRect SearchTextArea(WidgetRect field, float scale = 1) {
    return {field.x + 40 * scale, field.y + (field.height - 20 * scale) / 2,
            field.width - 52 * scale, 20 * scale};
}
// The launchpad frame is already a premultiplied BGRA bitmap. A small
// separable box blur gives the collection overlay a genuine blurred backdrop
// without another window or a D2D effect graph.
inline WidgetBitmap Blur(const WidgetBitmap& source, int radius) {
    if (radius <= 0 || !source.width || !source.height ||
        source.pixels.size() != static_cast<std::size_t>(source.width) * source.height) return {};
    // Blur a reduced snapshot rather than several million full-DPI pixels on
    // the UI thread. Premultiplied averaging keeps transparent text edges clean.
    if (std::max(source.width, source.height) > 512) {
        WidgetBitmap reduced{(source.width + 1) / 2, (source.height + 1) / 2, {}};
        reduced.pixels.resize(static_cast<std::size_t>(reduced.width) * reduced.height);
        for (unsigned y = 0; y < reduced.height; ++y)
            for (unsigned x = 0; x < reduced.width; ++x) {
                const auto a = source.pixels[static_cast<std::size_t>(y * 2) * source.width + x * 2];
                const auto b = source.pixels[static_cast<std::size_t>(y * 2) * source.width + std::min(x * 2 + 1, source.width - 1)];
                const auto c = source.pixels[static_cast<std::size_t>(std::min(y * 2 + 1, source.height - 1)) * source.width + x * 2];
                const auto d = source.pixels[static_cast<std::size_t>(std::min(y * 2 + 1, source.height - 1)) * source.width + std::min(x * 2 + 1, source.width - 1)];
                std::uint32_t pixel = 0;
                for (int shift : {0, 8, 16, 24})
                    pixel |= (((a >> shift & 255) + (b >> shift & 255) + (c >> shift & 255) + (d >> shift & 255)) / 4) << shift;
                reduced.pixels[static_cast<std::size_t>(y) * reduced.width + x] = pixel;
            }
        return Blur(reduced, std::max(1, (radius + 1) / 2));
    }
    const int width = static_cast<int>(source.width), height = static_cast<int>(source.height);
    const int window = radius * 2 + 1;
    std::vector<std::uint32_t> horizontal(source.pixels.size()), output(source.pixels.size());
    const auto channel = [](std::uint32_t p, int shift) { return static_cast<int>((p >> shift) & 255u); };
    for (int y = 0; y < height; ++y) {
        int b = 0, g = 0, r = 0, a = 0;
        const auto add = [&](int x, int sign) {
            const auto p = source.pixels[static_cast<std::size_t>(y) * width + std::clamp(x, 0, width - 1)];
            b += sign * channel(p, 0); g += sign * channel(p, 8); r += sign * channel(p, 16); a += sign * channel(p, 24);
        };
        for (int d = -radius; d <= radius; ++d) add(d, 1);
        for (int x = 0; x < width; ++x) {
            horizontal[static_cast<std::size_t>(y) * width + x] =
                static_cast<std::uint32_t>((a / window) << 24 | (r / window) << 16 | (g / window) << 8 | (b / window));
            add(x - radius, -1); add(x + radius + 1, 1);
        }
    }
    for (int x = 0; x < width; ++x) {
        int b = 0, g = 0, r = 0, a = 0;
        const auto add = [&](int y, int sign) {
            const auto p = horizontal[static_cast<std::size_t>(std::clamp(y, 0, height - 1)) * width + x];
            b += sign * channel(p, 0); g += sign * channel(p, 8); r += sign * channel(p, 16); a += sign * channel(p, 24);
        };
        for (int d = -radius; d <= radius; ++d) add(d, 1);
        for (int y = 0; y < height; ++y) {
            output[static_cast<std::size_t>(y) * width + x] =
                static_cast<std::uint32_t>((a / window) << 24 | (r / window) << 16 | (g / window) << 8 | (b / window));
            add(y - radius, -1); add(y + radius + 1, 1);
        }
    }
    WidgetBitmap result{source.width, source.height, std::move(output)};
    return result;
}
// Blurring spreads alpha outside the original round corners. Clip the final
// foreground too, so neither the snapshot nor its dimming tint squares them off.
inline void ClipRoundCorners(WidgetBitmap& frame, float radius) {
    radius = std::min(radius, std::min(frame.width, frame.height) / 2.f);
    if (radius <= 0) return;
    const auto edge = static_cast<unsigned>(std::ceil(radius));
    for (unsigned y = 0; y < edge; ++y)
        for (unsigned x = 0; x < edge; ++x) {
            const float dx = radius - (static_cast<float>(x) + .5f);
            const float dy = radius - (static_cast<float>(y) + .5f);
            const auto coverage = static_cast<unsigned>(std::lround(
                std::clamp(radius + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f) * 255));
            if (coverage == 255) continue;
            for (const auto row : {y, frame.height - 1 - y})
                for (const auto column : {x, frame.width - 1 - x}) {
                    auto& pixel = frame.pixels[static_cast<std::size_t>(row) * frame.width + column];
                    std::uint32_t clipped = 0;
                    for (const auto shift : {0, 8, 16, 24})
                        clipped |= (((pixel >> shift & 255) * coverage + 127) / 255) << shift;
                    pixel = clipped;
                }
        }
}

struct LaunchpadWindow::Impl {
    const bool compact;
    struct ItemMotion {
        DockSpring x, y, scale{1, 0};
        bool placed = false;
    };
    HINSTANCE instance;
    LaunchpadPorts ports;
    HWND window = nullptr, search = nullptr;
    ForegroundLease foregroundLease;
    WNDPROC searchProcedure = nullptr;
    HFONT font = nullptr;
    unsigned dpi = 96, searchDpi = 0;
    bool visible = false, closing = false, frosted = false, transparent = false, acrylic = false, modal = false, composing = false, reducedMotion = false;
    bool searchPainting = false, searchPaintPending = false, searchShown = false, preparingSearch = false;
    bool searchTimerPending = false;
    // The live EDIT is shown and focused as the opening starts but draws
    // nothing yet (the panel draws its raster); the hand-off at rest then only
    // swaps pixels, instead of showing and activating a window mid-glide.
    bool searchMasked = false;
    std::wstring presentedText;  // the EDIT text of the last PresentSearch
    bool collectionView = false, collectionClosing = false, collectionMoving = false, renaming = false, renameTile = false;
    int mainPage = 0, renamePage = 0;
    ui::MotionValue pageSlide;
    ui::MotionValue::TimePoint wheelSettleAt{};
    bool slidingPage = false, pageHandoff = false;
    float presentedPage = 0;
    int wheelRemainder = 0;
    std::string mainQuery, renameQuery;
    std::string collectionId, dropCollectionId, renameId;
    std::wstring collectionTitle;
    OrganizerDropTarget dropTarget;
    bool caretVisible = true, itemsMoving = false, dirty = false;
    UINT caretInterval = 0;
    COLORREF matte = 0;
    ULONG watch = 0;
    int page = 0, hover = -1;
    HitKind hoverKind = HitKind::None;
    std::string query;
    std::wstring typed;  // keys pressed before the search field appears
    std::vector<dock::Entry> all, shown;
    // Final (fully open) window rectangle in screen pixels, and its size in DIPs.
    RECT final{};
    float width = 0, height = 0;
    int panelScale=100,iconScale=100;RECT dockAnchor{};
    bool maximized = false;
    bool Full() const { return !compact && (FullScreenOnly || (MaximizeAvailable && maximized)); }
    bool FullScreenPresentation() const { return Full() || zoom.active; }
    // Keep the screen-sized presenter stationary in both directions. Only
    // the icon, field and pager coordinates move, not the wallpaper sample.
    struct Zoom {
        bool active = false;
        RECT screen{};
        Layout panelLayout, screenLayout;
        int smallPage = 0, largePage = 0;
        ui::MotionValue progress;
        float value = 0;
    } zoom;
    // Retain the last panel tint until the ordinary glass has a frame of
    // its own. A failed/unavailable material must not keep the clock alive.
    ui::MotionValue panelTint{0};
    float tintAlpha = 0;
    static constexpr auto TintFade = std::chrono::milliseconds(50);
    bool CoversScreen() const { return (visible || closing) && FullScreenPresentation(); }
    bool UsesGlass() const { return FullScreenPresentation() || (!transparent && !acrylic); }
    float Radius() const { return Full() ? 0.f : CornerRadius; }
    DockSpring presence, spreadX{1, 0}, spreadY{1, 0};
    DockSpring collectionExpand;
    WidgetRect collectionFrom;
    std::shared_ptr<const WidgetBitmap> collectionBackground, collectionSharp;
    std::map<std::string, ItemMotion> motion;
    double lastFrame = 0, holdUntil = 0;
    bool started = false, presenceMoving = false;
    // Staged opening: while the panel opens, the glass presents it together
    // with its content (one picture per frame); otherwise the glass window and
    // the layered foreground reach the screen independently and can land a frame
    // apart, which reads as stutter. Only with ready glass; see Compose.
    bool stage = false, stageForeground = false, stageHandoff = false;
    // The close stages the same way: the glass takes the frozen content over
    // (first frame drawn by both), then the foreground steps back.
    bool closeStage = false;
    int closeStageFrames = 0;
    float closeFrom = 1;
    BYTE lastReturnOpacity = 0;
    void FadeDesktopBars() {
        // The close spring loses most of its amplitude early. Map its square
        // root to a smooth fade over the last ~135 ms, including a reversal
        // from a partially opened grid. Never release input during the overlap.
        const float start = std::sqrt(.65f * closeFrom);
        const float end = std::sqrt(CloseCutoff);
        if (start <= end) return;
        const float t = std::clamp((start - std::sqrt(std::max(0.f, presence.value))) / (start - end), 0.f, 1.f);
        const auto alpha = static_cast<BYTE>(std::lround(254 * t * t * (3 - 2 * t)));
        if (alpha <= lastReturnOpacity) return;
        lastReturnOpacity = alpha;
        SetOverlayReturnOpacity(window, alpha);
        if (ports.returnOpacity) ports.returnOpacity(alpha);
    }
    // Close target and vertical sink of the current motion (see Sink).
    float closeSpread = CloseSpread;
    bool pendingClose = false;
    float sinkSpreadFrom = DropletX, sinkSpreadTo = 1, sinkFrom = OpenDrop, sinkTo = 0;
    std::uint32_t bitmapGeneration = 0;  // bumps whenever `bitmap` is re-rendered
    std::uint32_t composedGeneration = 0;  // the generation the staged foreground shows
    bool openingPainted = false;  // Show() has rendered the content the opening plays
    // Opening trace (ui_stall): dropped frames go to the local frame log.
    bool tracing = false;
    double traceStart = 0, traceLast = 0, traceRefresh = 1000.0 / 60;
    std::string traceGaps;
    void BeginTrace() {
        tracing = !reducedMotion;
        traceStart = ui_stall::Now();
        traceLast = 0;
        traceGaps.clear();
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        traceRefresh = GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) &&
                EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1
            ? 1000.0 / mode.dmDisplayFrequency : 1000.0 / 60;
    }
    enum class DragSample { Pointer, Release, Frame, Paint, DropUpdate, GhostMove, Preview };
    void StartDragDiagnostics() {
        if (!ui_stall::HasLogPath()) return;
        auto& d = dragDiagnostics;
        const auto sequence = d.sequence + 1;
        d = {};
        d.sequence = sequence;
        d.active = true;
        d.startedAt = ui_stall::Now();
        d.refreshMs = traceRefresh;
        d.dpi = dpi;
        d.itemCount = static_cast<int>(shown.size());
        const auto layout = CurrentLayout();
        d.pageSize = std::max(1, layout.columns * layout.rows);
        const auto begin = (std::min)(shown.size(), static_cast<std::size_t>(std::max(0, page)) * d.pageSize);
        d.pageItems = static_cast<int>((std::min)(shown.size() - begin, static_cast<std::size_t>(d.pageSize)));
        d.page = page + 1;
        d.pages = Pages();
        d.frosted = frosted; d.compact = compact; d.collection = collectionView; d.reducedMotion = reducedMotion;
        d.pixelWidth = bitmap.width; d.pixelHeight = bitmap.height;
        d.lastFrameAt = d.startedAt;
        FILETIME created{}, exited{}, kernel{}, user{};
        if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
            d.cpuStart = (static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
                         (static_cast<ULONGLONG>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
            d.cpuAvailable = true;
        }
    }
    void RecordDragSample(DragSample sample, double elapsedMs, double x = 0, double y = 0) const {
        auto& d = dragDiagnostics;
        if (!d.active && !d.finishPending) return;
        const auto add = [elapsedMs](double& total, double& maximum) {
            total += elapsedMs;
            maximum = (std::max)(maximum, elapsedMs);
        };
        switch (sample) {
        case DragSample::Pointer:
            ++d.pointerMoves;
            add(d.pointerMs, d.pointerMaxMs);
            if (d.hasPointer) d.pointerPathDip += std::hypot(x - d.lastX, y - d.lastY);
            d.lastX = x; d.lastY = y; d.hasPointer = true;
            break;
        case DragSample::Release: ++d.releases; add(d.pointerMs, d.pointerMaxMs); break;
        case DragSample::Frame: ++d.frames; add(d.frameMs, d.frameMaxMs); break;
        case DragSample::Paint: ++d.paints; add(d.paintMs, d.paintMaxMs); break;
        case DragSample::DropUpdate: ++d.dropUpdates; add(d.dropUpdateMs, d.dropUpdateMaxMs); break;
        case DragSample::GhostMove: ++d.ghostMoves; add(d.ghostMs, d.ghostMaxMs); break;
        case DragSample::Preview: add(d.previewMs, d.previewMaxMs); break;
        }
    }
    void RecordDragFrame(double at) {
        auto& d = dragDiagnostics;
        if (!d.active) return;
        if (d.lastFrameAt > 0) {
            const double gap = at - d.lastFrameAt;
            d.maxFrameGapMs = (std::max)(d.maxFrameGapMs, gap);
            if (gap > d.refreshMs * 1.6) ++d.missedFrames;
        }
        d.lastFrameAt = at;
    }
    void FinishDragDiagnostics(const char* outcome) {
        if (!dragDiagnostics.active) return;
        dragDiagnostics.active = false;
        dragDiagnostics.finishPending = true;
        dragDiagnostics.outcome = outcome;
    }
    void FlushDragDiagnostics() {
        auto& d = dragDiagnostics;
        if (!d.finishPending) return;
        char detail[1536]{};
        const double duration = (std::max)(0.0, ui_stall::Now() - d.startedAt);
        const double pointerCount = static_cast<double>(d.pointerMoves + d.releases);
        const double pointerAverage = pointerCount ? d.pointerMs / pointerCount : 0;
        const double frameAverage = d.frames ? d.frameMs / d.frames : 0;
        const double paintAverage = d.paints ? d.paintMs / d.paints : 0;
        const double dropAverage = d.dropUpdates ? d.dropUpdateMs / d.dropUpdates : 0;
        FILETIME created{}, exited{}, kernel{}, user{};
        double cpuMs = -1;
        if (d.cpuAvailable && GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
            const auto cpuEnd = (static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
                                (static_cast<ULONGLONG>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
            cpuMs = static_cast<double>(cpuEnd - d.cpuStart) / 10000.0;
        }
        std::snprintf(detail, sizeof(detail),
            "drag=%llu outcome=%s duration_ms=%.1f ui_cpu_ms=%.1f dpi=%u refresh_hz=%.1f material=%s reduced_motion=%d "
            "compact=%d collection=%d panel_px=%ux%u items=%d page_items=%d page_size=%d page=%d/%d "
            "ghost=%d pointer_moves=%llu pointer_releases=%llu pointer_avg_ms=%.3f pointer_max_ms=%.3f path_dip=%.1f "
            "drop_updates=%llu drop_changes=%llu drop_avg_ms=%.3f drop_max_ms=%.3f frames=%llu slow_frame_gaps=%llu "
            "frame_gap_max_ms=%.3f frame_avg_ms=%.3f frame_max_ms=%.3f paints=%llu paint_avg_ms=%.3f paint_max_ms=%.3f "
            "draw_ms=%.3f readback_ms=%.3f upload_ms=%.3f compose_ms=%.3f preview_calls=%llu preview_source_items=%llu "
            "preview_ms=%.3f preview_max_ms=%.3f "
            "ghost_moves=%llu ghost_ms=%.3f ghost_max_ms=%.3f",
            static_cast<unsigned long long>(d.sequence), d.outcome, duration, cpuMs, d.dpi, 1000.0 / d.refreshMs,
            d.frosted ? "frosted" : "liquid", d.reducedMotion ? 1 : 0, d.compact ? 1 : 0, d.collection ? 1 : 0,
            d.pixelWidth, d.pixelHeight, d.itemCount, d.pageItems, d.pageSize, d.page, d.pages,
            d.ghostPresented ? 1 : 0, static_cast<unsigned long long>(d.pointerMoves),
            static_cast<unsigned long long>(d.releases), pointerAverage, d.pointerMaxMs, d.pointerPathDip,
            static_cast<unsigned long long>(d.dropUpdates), static_cast<unsigned long long>(d.dropChanges),
            dropAverage, d.dropUpdateMaxMs, static_cast<unsigned long long>(d.frames),
            static_cast<unsigned long long>(d.missedFrames), d.maxFrameGapMs, frameAverage, d.frameMaxMs,
            static_cast<unsigned long long>(d.paints), paintAverage, d.paintMaxMs, d.drawMs, d.readbackMs, d.uploadMs,
            d.composeMs, static_cast<unsigned long long>(d.previewCalls), static_cast<unsigned long long>(d.previewSourceItems),
            d.previewMs, d.previewMaxMs,
            static_cast<unsigned long long>(d.ghostMoves), d.ghostMs, d.ghostMaxMs);
        ui_stall::Report("launchpad-drag", d.startedAt, d.refreshMs, {}, detail);
        const auto sequence = d.sequence;
        d = {};
        d.sequence = sequence;
    }
    void TraceFrame() {
        if (!tracing) return;
        const double now = ui_stall::Now();
        char gap[48]{};
        if (!traceLast) std::snprintf(gap, sizeof(gap), " first=%.0f", now - traceStart);
        else if (now - traceLast > traceRefresh * 1.6) std::snprintf(gap, sizeof(gap), " %.0f@%.0f", now - traceLast, traceLast - traceStart);
        if (traceGaps.size() < 4096) traceGaps += gap;
        traceLast = now;
    }
    void ReportOpen() {
        if (!tracing) return;
        tracing = false;
        // The first frame alone is not a drop.
        if (traceGaps.find('@') != std::string::npos) ui_stall::Report("launchpad-open", traceStart, traceRefresh, traceGaps);
    }
    // Dragging (indices into `shown`).
    int pressed = -1, dragged = -1, drop = -1;
    HitResult pressedControl;
    bool pointerDown = false;
    std::string movingPress;
    std::vector<std::size_t> previewOrder;
    bool outside = false;  // the dragged item is over the Dock
    bool refreshPending = false;
    POINT pressPoint{};
    float dragX = 0, dragY = 0, grabX = 0, grabY = 0;
    struct DragDiagnostics {
        std::uint64_t sequence = 0;
        bool active = false, finishPending = false, ghostPresented = false, cpuAvailable = false;
        const char* outcome = "cancel";
        double startedAt = 0, refreshMs = 1000.0 / 60, lastFrameAt = 0;
        double pointerMs = 0, pointerMaxMs = 0, frameMs = 0, frameMaxMs = 0;
        double paintMs = 0, paintMaxMs = 0, dropUpdateMs = 0, dropUpdateMaxMs = 0;
        double drawMs = 0, readbackMs = 0, uploadMs = 0, composeMs = 0, ghostMs = 0, ghostMaxMs = 0;
        double previewMs = 0, previewMaxMs = 0;
        double maxFrameGapMs = 0, pointerPathDip = 0, lastX = 0, lastY = 0;
        unsigned dpi = 96;
        int itemCount = 0, pageItems = 0, pageSize = 0, page = 0, pages = 0;
        std::uint64_t pointerMoves = 0, releases = 0, frames = 0, missedFrames = 0;
        std::uint64_t paints = 0, dropUpdates = 0, dropChanges = 0;
        std::uint64_t previewCalls = 0, previewSourceItems = 0, ghostMoves = 0;
        ULONGLONG cpuStart = 0;
        bool hasPointer = false;
        bool frosted = false, compact = false, collection = false, reducedMotion = false;
        unsigned pixelWidth = 0, pixelHeight = 0;
    };
    mutable DragDiagnostics dragDiagnostics;
    ULONGLONG edgeSince = 0;
    int edgeDirection = 0;
    std::unique_ptr<WidgetCanvas> canvas;
    WidgetBitmap bitmap;
    std::unique_ptr<WidgetCanvas> animationCanvas;
    WidgetBitmap animationBitmap;
    LayeredSurface animationSurface;
    std::shared_ptr<const WidgetBitmap> animationSource, searchFrame;
    std::unique_ptr<Dib> searchBlack, searchWhite;
    int searchWidth = 0, searchHeight = 0;
    LayeredSurface surface;
    // A fixed fullscreen foreground only needs a new submission if its
    // opacity or its pixels change. A page turn writes directly to the DIB.
    int presentedOpacity = -1;
    int presentedShade = -1;
    bool transformed = false;
    LaunchpadRevealRaster reveal;
    ui::MotionValue glassMix{0};
    float backdrop = 0;
    LaunchpadReveal RevealPose() const {
        return LaunchpadReveal::At(Full() && !collectionView && !slidingPage ? presence.value : 1.f, width, height);
    }
    int BackdropShade() const {
        return static_cast<int>(std::lround(132 * (1 - backdrop)));
    }
    bool AdvanceBackdrop() {
        if (!Full() || reducedMotion || stage || closing) return false;
        const auto oldShade = BackdropShade();
        if (material.State() != WidgetMaterialState::Ready) {
            glassMix.Snap(backdrop = 0);
            dirty |= collectionView && oldShade != BackdropShade();
            return false;
        }
        // A late first capture has its own clock. Never introduce it at the
        // grid's current (possibly almost opaque) alpha.
        const auto tick = ui::MotionValue::Clock::now();
        glassMix.Retarget(1, tick, BackdropFade);
        backdrop = glassMix.Value(tick);
        dirty |= collectionView && oldShade != BackdropShade();
        return glassMix.Active(tick);
    }
    // While the glass presents the panel the window shows this instead: every
    // pixel at alpha 1 and full window opacity, invisible yet hit-testable.
    // (A window opacity of 1 makes Windows treat every pixel as transparent to
    // the pointer: wheel, clicks and drags fell through to the desktop.)
    LayeredSurface hitSurface;
    bool ComposeHitSurface(POINT at, SIZE size) {
        if (hitSurface.Width() != bitmap.width || hitSurface.Height() != bitmap.height) {
            if (!hitSurface.EnsureSize(bitmap.width, bitmap.height)) return false;
            std::fill_n(hitSurface.Pixels(), bitmap.pixels.size(), 0x01000000u);
        }
        presentedOpacity = -1;
        return hitSurface.Compose(window, at, size, {}, 255);
    }
    // The dragged item follows the pointer in its own topmost layered window:
    // inside the panel it is no longer clipped by the client edge, and over the
    // Dock it stays above it. Present once per gesture, then only move it.
    HWND ghost = nullptr;
    std::unique_ptr<WidgetCanvas> ghostCanvas;
    WidgetBitmap ghostBitmap;
    LayeredSurface ghostSurface;
    float ghostSize = 0;
    bool ghostPlaced = false;
    WidgetMaterialRuntime material;
    bool materialNeedsReattach = false;
    IceMaterialParameters lastMaterial{};
    // The staged open or close as a timeline the glass follows by display time
    // (see IceMaterialParameters::timeline): the springs are closed-form, so
    // sampling them ahead gives exactly the states Step() reaches.
    static constexpr float TimelineStepMs = 2;
    std::vector<IceMaterialKeyframe> timeline;
    std::vector<std::array<DockSpring, 3>> timelineSprings;  // spreadX, spreadY, presence per frame
    LONGLONG timelineStart = 0;
    // The springs as the glass shows them `aheadMs` from now (it presents for the
    // next refresh), from the running timeline; false without one.
    bool TimelineState(double aheadMs, DockSpring& x, DockSpring& y, DockSpring& fade) const {
        if (timelineSprings.empty()) return false;
        LARGE_INTEGER now{}, frequency{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        const double t = (static_cast<double>(now.QuadPart - timelineStart) * 1000.0 / static_cast<double>(frequency.QuadPart) + aheadMs) / TimelineStepMs;
        const double last = static_cast<double>(timelineSprings.size() - 1);
        const double clamped = std::clamp(t, 0.0, last);
        const auto index = static_cast<std::size_t>(clamped);
        const auto& a = timelineSprings[index];
        const auto& b = timelineSprings[std::min(index + 1, timelineSprings.size() - 1)];
        const float f = static_cast<float>(clamped - static_cast<double>(index));
        const auto mix = [f](const DockSpring& p, const DockSpring& q) {
            return DockSpring{p.value + (q.value - p.value) * f, p.velocity + (q.velocity - p.velocity) * f};
        };
        x = mix(a[0], b[0]); y = mix(a[1], b[1]); fade = mix(a[2], b[2]);
        return true;
    }
    double RefreshMs() const {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        return GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) &&
                EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1
            ? 1000.0 / mode.dmDisplayFrequency : 1000.0 / 60;
    }
    IceMaterialKeyframe Keyframe(float x, float y, float fade) const {
        const float sx = std::clamp(x, .05f, MaxSpread), sy = std::clamp(y, .05f, MaxSpread);
        const float s = std::max(.05f, std::min(sx, sy));
        const float frameWidth = width * sx, frameHeight = height * sy;
        const float offsetX = (frameWidth - width * s) / 2, offsetY = (frameHeight - height * s) / 2;
        const float sink = Sink(x);
        IceMaterialKeyframe k{};
        k.lensX = (width - frameWidth) / 2;
        k.lensY = (height - frameHeight) / 2 + sink;
        k.lensWidth = frameWidth;
        k.lensHeight = frameHeight;
        k.contentX = offsetX;
        k.contentY = offsetY;
        k.contentWidth = width * s;
        k.contentHeight = height * s;
        k.opacity = std::clamp(fade * 1.6f, 0.f, 1.f);
        // The labels and icons follow the panel: faint frost hardly shows over
        // the wallpaper, so content on the same curve looked as if the text
        // arrived first. It starts once the panel is half in and leaves first.
        const float c = std::clamp((fade - .3f) / .6f, 0.f, 1.f);
        k.contentOpacity = c * c * (3 - 2 * c);
        k.cornerRadius = Radius() * std::min(s, 1.f);
        if (Full()) {
            const auto pose = LaunchpadReveal::At(fade, width, height);
            k.contentOpacity = std::clamp(fade, 0.f, 1.f);
            k.opacity = std::min(1.f, k.contentOpacity * 1.12f);
            k.lensX = k.lensY = 0;
            k.lensWidth = width;
            k.lensHeight = height;
            k.contentWidth = width * pose.scale;
            k.contentHeight = height * pose.scale;
            k.contentX = pose.x;
            k.contentY = pose.y;
        }
        return k;
    }
    // `aheadMs`: the first frame belongs that far in the future (a resumed motion
    // starts where the glass will show its previous one at the next refresh).
    void BuildTimeline(bool closingMotion, double aheadMs = 0) {
        timeline.clear();
        timelineSprings.clear();
        LARGE_INTEGER now{}, frequency{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        timelineStart = now.QuadPart + static_cast<LONGLONG>(aheadMs * static_cast<double>(frequency.QuadPart) / 1000.0);
        DockSpring x = spreadX, y = spreadY, fade = presence;
        const float dt = TimelineStepMs / 1000;
        timeline.push_back(Keyframe(x.value, y.value, fade.value));
        timelineSprings.push_back({x, y, fade});
        for (int i = 0; i < 1500; ++i) {
            bool moving;
            if (closingMotion) {
                x.Step(closeSpread, dt, CloseOmega, CloseZeta, .002f, false);
                y.Step(closeSpread, dt, CloseOmega, CloseZeta, .002f, false);
                moving = fade.Step(0, dt, Full() ? FullCloseOmega : CloseOmega, CloseZeta, .002f, false)
                    && fade.value >= CloseCutoff;
            } else {
                moving = x.Step(1, dt, SpreadXOmega, SpreadXZeta, .001f, false) |
                         y.Step(1, dt, SpreadYOmega, SpreadYZeta, .001f, false) |
                         fade.Step(1, dt, Full() ? FullOpenOmega : FadeOmega, FadeZeta, .002f, false);
            }
            timeline.push_back(Keyframe(x.value, y.value, fade.value));
            timelineSprings.push_back({x, y, fade});
            if (!moving) break;
        }
    }
    FrameClock clock;
    Impl(HINSTANCE i, LaunchpadPorts p, Presentation presentation)
        : compact(presentation == Presentation::CollectionPopup), instance(i), ports(std::move(p)) {}
    ~Impl() { Stop(); }
    Layout CurrentLayout() const {
        if (compact) return PopupLayoutFor(width, height);
        if (!Full()) return LayoutFor(width, height, collectionView, iconScale);
        return MaximizedLayoutFor(final, dpi, collectionView, iconScale);
    }
    Layout PresentedLayout() const {
        auto layout = CurrentLayout();
        if (!zoom.active) return layout;
        layout.search = BlendRect(zoom.panelLayout.search, zoom.screenLayout.search, zoom.value);
        layout.add = BlendRect(zoom.panelLayout.add, zoom.screenLayout.add, zoom.value);
        layout.maximize = BlendRect(zoom.panelLayout.maximize, zoom.screenLayout.maximize, zoom.value);
        layout.page = BlendRect(zoom.panelLayout.page, zoom.screenLayout.page, zoom.value);
        layout.grid = BlendRect(zoom.panelLayout.grid, zoom.screenLayout.grid, zoom.value);
        return layout;
    }
    WidgetRect TitleField() const { return compact ? CurrentLayout().search : WidgetRect{width / 2 - 120, height - 44, 240, 30}; }
    bool SearchReady() const {
        return visible && !closing && !renaming && !zoom.active && !presenceMoving && !collectionMoving && !collectionClosing &&
               (!collectionView || !compact);
    }
    float IconSide(WidgetRect cell)const{return std::max(1.f,std::min({(Full()?88.f:IconSize)*static_cast<float>(compact?100:iconScale)/100,cell.width-20,cell.height-LabelHeight-14}));}
    WidgetRect CollectionPanel() const {
        const float e = std::clamp(collectionExpand.value, 0.f, 1.f);
        const auto target = LayoutFor(width, height, true).panel;
        return {collectionFrom.x + (target.x - collectionFrom.x) * e,
                collectionFrom.y + (target.y - collectionFrom.y) * e,
                collectionFrom.width + (target.width - collectionFrom.width) * e,
                collectionFrom.height + (target.height - collectionFrom.height) * e};
    }
    WidgetRect MapCollectionRect(WidgetRect r) const {
        if (!collectionView) return r;
        const auto target = LayoutFor(width, height, true).panel;
        const auto panel = CollectionPanel();
        const float sx = panel.width / target.width, sy = panel.height / target.height;
        return {panel.x + (r.x - target.x) * sx, panel.y + (r.y - target.y) * sy, r.width * sx, r.height * sy};
    }
    float CollectionScale() const {
        if (!collectionView) return 1;
        const auto target = LayoutFor(width, height, true).panel;
        const auto panel = CollectionPanel();
        return std::min(panel.width / target.width, panel.height / target.height);
    }
    float CollectionAlpha() const { return collectionView ? std::clamp(collectionExpand.value, 0.f, 1.f) : 1.f; }
    // A drag only changes the order when the gap crosses a slot. Keep indices
    // so input, spring steps and drawing never copy paths or collection data.
    void RebuildPreview() {
        previewOrder.clear();
        if (dragged < 0 || drop < 0 || dragged == drop ||
            static_cast<std::size_t>(std::max(dragged, drop)) >= shown.size()) return;
        const double traceStarted = dragDiagnostics.active ? ui_stall::Now() : 0;
        auto traceSample = ScopeExit([this, traceStarted] {
            if (traceStarted) RecordDragSample(DragSample::Preview, ui_stall::Now() - traceStarted);
        });
        if (dragDiagnostics.active) {
            ++dragDiagnostics.previewCalls;
            dragDiagnostics.previewSourceItems += shown.size();
        }
        previewOrder.resize(shown.size());
        std::iota(previewOrder.begin(), previewOrder.end(), std::size_t{0});
        const bool fixedCollections = !collectionView && !shown[dragged].collection;
        const int step = drop > dragged ? 1 : -1;
        int gap = dragged;
        for (int i = dragged + step; i != drop + step; i += step) {
            if (fixedCollections && shown[i].collection) continue;
            std::swap(previewOrder[gap], previewOrder[i]);
            gap = i;
        }
    }
    int PageSize() const {const auto layout=CurrentLayout();return std::max(1,layout.columns*layout.rows);}
    int Pages() const { return std::max(1, static_cast<int>((shown.size() + PageSize() - 1) / PageSize())); }
    struct PageView {
        const Impl& owner;
        std::size_t first, count;
        std::size_t size() const { return count; }
        bool empty() const { return count == 0; }
        const dock::Entry& operator[](std::size_t i) const {
            const auto index = first + i;
            return owner.shown[owner.dragged < 0 || owner.previewOrder.empty() ? index : owner.previewOrder[index]];
        }
    };
    PageView PageAt(int index) const {
        const auto size = static_cast<std::size_t>(PageSize());
        const auto first = std::min(shown.size(), static_cast<std::size_t>(std::max(0, index)) * size);
        return {*this, first, std::min(shown.size() - first, size)};
    }
    PageView CurrentPage() const { return PageAt(page); }
    // Take an owned snapshot for callers that can refresh the list via a callback.
    std::vector<dock::Entry> PageEntries() const {
        const auto items = CurrentPage();
        std::vector<dock::Entry> result;
        result.reserve(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) result.push_back(items[i]);
        return result;
    }
    std::vector<dock::Entry> IconEntries() const {
        auto result = PageEntries();
        if (!slidingPage) return result;
        const int first = static_cast<int>(std::floor(presentedPage));
        const int last = static_cast<int>(std::ceil(presentedPage));
        for (int index = first; index <= last; ++index) {
            if (index == page) continue;
            const auto items = PageAt(index);
            for (std::size_t i = 0; i < items.size(); ++i) result.push_back(items[i]);
        }
        return result;
    }
    // Content scale: uniform, the smaller spread, so icons never stretch.
    // The rise (OpenDrop) follows the unfolding itself, not the fade, so the
    // panel moves on one rhythm: open from the droplet, close toward CloseSpread.
    // Each motion carries the sink from where the panel sits when it starts, so a
    // reversal (close mid-opening, reopen mid-closing) never shifts the panel.
    float Sink(float spread) const {
        const float span = sinkSpreadTo - sinkSpreadFrom;
        const float t = std::abs(span) < .001f ? 1.f : std::clamp((spread - sinkSpreadFrom) / span, 0.f, 1.f);
        return sinkFrom + (sinkTo - sinkFrom) * t;
    }
    void AimSink(float spread, bool closingMotion) {
        sinkFrom = Sink(spread);
        sinkSpreadFrom = spread;
        sinkSpreadTo = closingMotion ? closeSpread : 1.f;
        sinkTo = closingMotion ? static_cast<float>(OpenDrop) : 0.f;
    }
    float Scale() const { return Full() ? 1.f : std::max(.05f, std::min(spreadX.value, spreadY.value)); }
    // Frame size relative to the final panel, per axis (may overshoot 1).
    float SpreadX() const { return std::clamp(spreadX.value, .05f, MaxSpread); }
    float SpreadY() const { return std::clamp(spreadY.value, .05f, MaxSpread); }
    bool IsDragged(const dock::Entry& entry) const {
        return dragged >= 0 && entry.path == shown[static_cast<std::size_t>(dragged)].path;
    }
    bool EnsureGhost() {
        if (ghost) return true;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = instance;
        wc.lpfnWndProc = DefWindowProcW;
        wc.lpszClassName = DragGhostClass;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        ghost = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOPMOST,
                                DragGhostClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
        if (!ghost) return false;
        window_layer::Register(ghost,window_layer::Kind::Popup,window);
        ghostCanvas = std::make_unique<WidgetCanvas>();
        return true;
    }
    // Render the dragged icon once per gesture; moving it only repositions the
    // window, so a drag costs one small layered update per pointer message
    // instead of a full panel render per frame.
    bool PresentGhost() {
        if (dragged < 0 || static_cast<std::size_t>(dragged) >= shown.size() || !EnsureGhost()) return false;
        ghostPlaced = false;
        const auto& entry = shown[static_cast<std::size_t>(dragged)];
        const auto cell = Cell(CurrentLayout(), dragged % PageSize());
        ghostSize = IconSide(cell) * 1.12f;
        const float padding = 6, side = ghostSize + padding * 2;
        if (!ghostCanvas->Begin(side, side, dpi)) return false;
        const WidgetRect icon{padding, padding, ghostSize, ghostSize};
        // No backing shadow: a hard square behind icons with transparent margins
        // read as a dark tile under the dragged icon.
        if (entry.collection) ghostCanvas->Rounded(icon, ghostSize * .22f, 0xffffff, .14f);
        else if (const auto iconBitmap = ports.icon ? ports.icon(entry.path) : nullptr)
            ghostCanvas->ImageBitmap(iconBitmap, icon, 1.f);
        else ghostCanvas->Rounded(icon, ghostSize * .22f, 0xffffff, .12f);
        return ghostCanvas->Finish(ghostBitmap);
    }
    void MoveGhost() {
        const double traceStarted = dragDiagnostics.active ? ui_stall::Now() : 0;
        auto traceSample = ScopeExit([this, traceStarted] {
            if (traceStarted) RecordDragSample(DragSample::GhostMove, ui_stall::Now() - traceStarted);
        });
        if (!ghost || dragged < 0) return;
        POINT origin{static_cast<LONG>(std::lround((dragX - grabX) * dpi / 96)) - 6,
                     static_cast<LONG>(std::lround((dragY - grabY) * dpi / 96)) - 6};
        ClientToScreen(window, &origin);
        if (!ghostPlaced) {
            if (!ghostSurface.Present(ghost, ghostBitmap, &origin)) return;
            ghostPlaced = true;
            // Registration clears legacy TOPMOST. Lift the drag image above
            // its active launchpad within the ordinary application band.
            SetWindowPos(ghost,HWND_TOP,0,0,0,0,
                SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
            return;
        }
        // Moving an already presented layered window reuses its pixels; a
        // per-message UpdateLayeredWindow would re-upload and sync the
        // compositor on every pointer sample.
        SetWindowPos(ghost, nullptr, origin.x, origin.y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    }
    void HideGhost() { if (ghost) ShowWindow(ghost, SW_HIDE); }
    void DestroyGhost() {
        HideGhost();
        if (ghost) { const auto old = ghost; ghost = nullptr; DestroyWindow(old); }
        ghostCanvas.reset();
        ghostSurface.Release();
        ghostSize = 0;
        ghostPlaced = false;
    }
    void ReleaseIdleResources() {
        if (visible || closing) return;
        if (window) KillTimer(window, IdleReleaseTimer);
        DestroySearch();
        DestroyGhost();
        material.Detach();
        materialNeedsReattach = false;
        lastMaterial = {};
        ForgetAcrylicWindow(window);
        surface.Release();
        animationSurface.Release();
        hitSurface.Release();
        animationCanvas.reset();
        animationBitmap = {};
        animationSource.reset();
        canvas.reset();
        bitmap = {};
        collectionBackground.reset();
        collectionSharp.reset();
    }
    bool Create() {
        if (window) return true;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = instance;
        wc.lpfnWndProc = Procedure;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = compact ? lume::window_ids::CollectionPopupClass : ClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, wc.lpszClassName, compact ? dock_ui::Text(L"Lume 收纳", L"Lume 收納", L"Lume Collection") : dock_ui::Text(L"Lume 启动台", L"Lume 啟動台", L"Lume Launchpad"), WS_POPUP,
                                 0, 0, 1, 1, nullptr, nullptr, instance, this);
        if (!window) return false;
        window_layer::Register(window,window_layer::Kind::Popup);
        // Drop files or Windows shell items onto a collection or the flat grid.
        // The target is attached to this window only; it never touches Explorer.
        dropTarget.Attach(window,
            [this](const OrganizerDropFeedback& feedback) { DropFeedback(feedback); },
            [this](const std::vector<std::string>& paths, POINT point) { return DropExternal(paths, point); },
            true);
        return true;
    }
    void Filter() {
        EndPageSlide();
        shown = ports.filter ? ports.filter(all, query) : all;
        RebuildPreview();
        page = std::clamp(page, 0, Pages() - 1);
        hover = -1;
        if (ports.pageChanged) ports.pageChanged();
    }
    void Refresh() {
        if (collectionClosing) return;
        // A desktop change during a drag must not renumber the items under the
        // pointer; apply it once the drag ends.
        if (dragged >= 0) { refreshPending = true; return; }
        all = ports.entries ? ports.entries() : std::vector<dock::Entry>{};
        Filter();
    }
    void SetCollectionView(std::string id, std::string title) {
        EndZoom();
        EndPageSlide();
        if (compact) {
            const bool changed = collectionId != id;
            collectionId = std::move(id); collectionTitle = OrganizerWide(title);
            collectionView = true; collectionClosing = false; collectionExpand = {1, 0};
            if (changed) { page = 0; query.clear(); }
            Refresh();
            if (visible) { Animate(); Paint(); }
            return;
        }
        if (!id.empty() && collectionView && !collectionClosing && id == collectionId) {
            collectionTitle = OrganizerWide(title);
            Refresh();
            if (visible) Paint();
            return;
        }
        if (id.empty() && collectionView && visible) {
            collectionClosing = true;
            FreezeSearch();
            SetFocus(window);
            Animate();
            if (reducedMotion) FinishCollectionClose();
            Paint();
            return;
        }
        const bool opening = !id.empty() && !collectionView;
        if (opening) {
            mainPage = page; mainQuery = query;
            FreezeSearch();
            Paint(); // Include the exact input text in the collection backdrop.
            collectionSharp = std::make_shared<const WidgetBitmap>(bitmap);
            // Snapshot the main grid before switching content. The expanded
            // collection is drawn over this genuinely blurred frame.
            auto blurred = Blur(bitmap, std::max(1, MulDiv(20, static_cast<int>(dpi), 96)));
            collectionBackground = blurred.pixels.empty()
                ? nullptr : std::make_shared<const WidgetBitmap>(std::move(blurred));
            collectionExpand = {0, 0};
            collectionFrom = {width / 2, height / 2, 1, 1};
            const auto mainLayout = CurrentLayout();
            const auto entries = PageEntries();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (!entries[i].collection || entries[i].collectionId != id) continue;
                const auto cell = Cell(mainLayout, static_cast<int>(i));
                const float base = IconSide(cell);
                const float top = cell.y + (cell.height - base - LabelHeight - 6) / 2;
                collectionFrom = {cell.x + (cell.width - base) / 2, top, base, base};
                break;
            }
        } else if (id.empty()) {
            collectionBackground.reset();
            collectionSharp.reset();
            collectionExpand = {0, 0};
            collectionFrom = {};
        }
        collectionId = std::move(id);
        collectionClosing = false;
        collectionView = !collectionId.empty();
        collectionTitle = OrganizerWide(title);
        if (search) ShowWindow(search, SW_HIDE);
        searchShown = searchMasked = false;
        renaming = false;
        renameTile = false;
        renameId.clear();
        query.clear();
        typed.clear();
        page = 0;
        if (search) {
            preparingSearch = true;
            SetWindowTextW(search, L"");
            preparingSearch = false;
            PositionSearch();
            PresentSearch();
        }
        Refresh();
        if (visible) {
            SetFocus(window);
            collectionMoving = opening && !reducedMotion;
            if (reducedMotion) collectionExpand = {collectionView ? 1.f : 0.f, 0};
            Animate();
            Paint();
            if (SearchReady()) BeginSearch();
        }
    }
    void FinishCollectionClose() {
        collectionClosing = collectionView = collectionMoving = false;
        collectionId.clear(); collectionTitle.clear();
        collectionExpand = {}; collectionFrom = {};
        collectionBackground.reset(); collectionSharp.reset();
        query = mainQuery; page = mainPage;
        Refresh();
        if (search) {
            preparingSearch = true;
            SetWindowTextW(search, OrganizerWide(query).c_str());
            preparingSearch = false;
            PositionSearch();
            PresentSearch();
        }
    }
    // The tile label is where a desktop-style inline rename belongs. Reuse the
    // native EDIT and move it over that label instead of the top search field.
    void PositionRename() {
        if (!search || !window) return;
        const auto layout = CurrentLayout();
        const auto entries = PageEntries();
        int index = -1;
        for (std::size_t i = 0; i < entries.size(); ++i)
            if (entries[i].collection && entries[i].collectionId == renameId) { index = static_cast<int>(i); break; }
        if (index < 0) { PositionSearch(); return; }
        const auto cell = Cell(layout, index);
        const float base = IconSide(cell);
        const float top = cell.y + (cell.height - base - LabelHeight - 6) / 2;
        const WidgetRect r{cell.x + 4, top + base + 6, cell.width - 8, LabelHeight};
        const float scale = static_cast<float>(dpi) / 96;
        SetWindowPos(search, nullptr, final.left + static_cast<int>(r.x * scale),
                     final.top + static_cast<int>(r.y * scale),
                     static_cast<int>(r.width * scale), static_cast<int>(r.height * scale),
                     SWP_NOACTIVATE | SWP_NOZORDER);
        if (searchDpi != dpi) {
            searchDpi = dpi;
            const auto replacement = CreateFontW(-MulDiv(static_cast<int>(LabelSize), static_cast<int>(dpi), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                                 DEFAULT_PITCH, ui_font::Family(L"搜索"));
            if (replacement) {
                SendMessageW(search, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), FALSE);
                if (font) DeleteObject(font);
                font = replacement;
            }
        }
        if (searchShown) RequestSearchPaint();
    }
    void BeginRename(std::string id, std::string title) {
        EndZoom();
        EndPageSlide();
        if (renaming) EndRename(false);
        if (id.empty() || !PrepareSearch()) return;
        renameQuery = query;
        renamePage = page;
        renameId = std::move(id);
        renameTile = !collectionView;
        renaming = true;
        SetWindowLongPtrW(search, GWL_STYLE, (GetWindowLongPtrW(search, GWL_STYLE) & ~(ES_CENTER | ES_RIGHT)) | ES_CENTER);
        searchDpi = 0;
        preparingSearch = true;
        const bool set = SetWindowTextW(search, OrganizerWide(title).c_str()) != FALSE;
        preparingSearch = false;
        if (!set) { EndRename(false); return; }
        typed.clear();
        searchShown = true;
        if (renameTile) PositionRename();
        else PositionSearch();
        Paint();
        ShowWindow(search, SW_SHOW);
        SetFocus(search);
        SendMessageW(search, EM_SETSEL, 0, -1);
    }
    void EndRename(bool commit) {
        if (!renaming) return;
        const auto title = OrganizerUtf8(SearchText());
        const auto id = renameId;
        // The rename callback can refresh/reset the collection view. Preserve
        // navigation locally and restore the reused search EDIT afterwards.
        const auto previousQuery = renameQuery;
        const int previousPage = renamePage;
        searchShown = searchMasked = false;
        if (search) ShowWindow(search, SW_HIDE);
        if (commit && !title.empty() && !id.empty() && ports.rename) ports.rename(id, title);
        renaming = false;
        renameTile = false;
        renameId.clear();
        renameQuery.clear();
        query = previousQuery;
        page = previousPage;
        Refresh();
        if (search) {
            preparingSearch = true;
            SetWindowTextW(search, OrganizerWide(query).c_str());
            preparingSearch = false;
            SetWindowLongPtrW(search, GWL_STYLE, GetWindowLongPtrW(search, GWL_STYLE) & ~(ES_CENTER | ES_RIGHT));
            SendMessageW(search, EM_SETSEL, 0, 0);
            searchDpi = 0;
            PositionSearch();
        }
        if (visible) {
            if (!collectionView || !compact) BeginSearch();
            else SetFocus(window);
        }
        Paint();
    }
    std::string CollectionAt(POINT client) const {
        if (collectionView) return collectionId;
        const float x = ClientX(client.x);
        const float y = ClientY(client.y);
        if (zoom.active) {
            const auto* entry = ZoomEntryAt(x, y);
            return entry && entry->collection ? entry->collectionId : std::string{};
        }
        const auto hit = Hit(CurrentLayout(), PageEntries().size(), page, Pages(), x, y, false);
        if (hit.kind != HitKind::Item || hit.index < 0) return {};
        const auto items = PageEntries();
        if (static_cast<std::size_t>(hit.index) >= items.size()) return {};
        const auto& entry = items[static_cast<std::size_t>(hit.index)];
        return entry.collection ? entry.collectionId : std::string{};
    }
    void DropFeedback(const OrganizerDropFeedback& feedback) {
        const auto id = feedback.phase != OrganizerDropFeedback::Phase::Leave && feedback.supported
            ? CollectionAt(feedback.point) : std::string{};
        if (id != dropCollectionId) {
            dropCollectionId = id;
            Paint();
        }
    }
    bool DropExternal(const std::vector<std::string>& paths, POINT client) {
        const auto id = CollectionAt(client);
        dropCollectionId.clear();
        Paint();
        if (!id.empty() && ports.dropIntoCollection) return ports.dropIntoCollection(paths, id);
        return ports.dropPaths ? ports.dropPaths(paths) : false;
    }
    dock::Edge dockEdge = dock::Edge::Bottom;
    bool Geometry(RECT dockBounds){
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(MonitorFromRect(&dockBounds, MONITOR_DEFAULTTOPRIMARY), &info)) return false;
        if (!visible&&!closing) SetWindowPos(window, nullptr, info.rcWork.left, info.rcWork.top, 1, 1, SWP_NOACTIVATE | SWP_NOZORDER);
        dpi = GetDpiForWindow(window);
        if (!dpi) dpi = 96;
        const auto px = [&](float dip) { return static_cast<int>(std::lround(dip * static_cast<float>(dpi) / 96)); };
        const int workWidth = info.rcWork.right - info.rcWork.left;
        const int gap = px(16);
        if (Full()) {
            const auto& screen = info.rcMonitor;
            if (screen.right - screen.left < px(480.f) || screen.bottom - screen.top < px(320.f)) return false;
            final = screen;
            width = static_cast<float>(screen.right - screen.left) * 96 / dpi;
            height = static_cast<float>(screen.bottom - screen.top) * 96 / dpi;
            dockAnchor = dockBounds;
            return true;
        }
        if (dockEdge != dock::Edge::Bottom) {
            const auto inside = SpaceInsideDock(info.rcWork, dockBounds, dockEdge, gap);
            const LONG maxWidth = inside.right - inside.left, maxHeight = inside.bottom - inside.top;
            const LONG w = std::min<LONG>(maxWidth - px(16), px(compact ? 390.f : PreferredWidth * panelScale / 100.f));
            const LONG h = std::min<LONG>(maxHeight - px(16), px(compact ? 400.f : PreferredHeight * panelScale / 100.f));
            if (w < px(compact ? 280.f : 480.f) || h < px(compact ? 280.f : 320.f)) return false;
            const POINT origin = DockPopupOrigin(inside, dockBounds, dockEdge, w, h);
            final = {origin.x, origin.y, origin.x + w, origin.y + h};
            width = static_cast<float>(w) * 96 / dpi;
            height = static_cast<float>(h) * 96 / dpi;
            dockAnchor = dockBounds;
            return true;
        }
        const int below = dockBounds.bottom > dockBounds.top ? dockBounds.top - gap : info.rcWork.bottom - gap;
        const int w = std::min(px(compact ? 390.f : PreferredWidth*static_cast<float>(panelScale)/100), workWidth - px(40));
        const int h = std::min(px(compact ? 400.f : PreferredHeight*static_cast<float>(panelScale)/100), static_cast<int>(below - info.rcWork.top - gap));
        if (w < px(compact ? 280.f : 480.f) || h < px(compact ? 280.f : 320.f)) return false;
        const int x = compact ? std::clamp(static_cast<int>((dockBounds.left + dockBounds.right - w) / 2),
                                         static_cast<int>(info.rcWork.left) + px(12), static_cast<int>(info.rcWork.right) - w - px(12))
                              : info.rcWork.left + (workWidth - w) / 2;
        const int y = std::max(static_cast<int>(info.rcWork.top) + gap, below - h);
        final = {x, y, x + w, y + h};
        width = static_cast<float>(w) * 96 / dpi;
        height = static_cast<float>(h) * 96 / dpi;
        dockAnchor=dockBounds;return true;
    }
    bool SetAppearance(int nextPanel,int nextIcon){
        if(nextPanel<dock::MinLaunchpadScale||nextPanel>dock::MaxLaunchpadScale||
           nextIcon<dock::MinLaunchpadIconScale||nextIcon>dock::MaxLaunchpadIconScale)return false;
        if(panelScale==nextPanel&&iconScale==nextIcon)return true;
        EndPageSlide();
        EndZoom();
        const int oldPanel=panelScale,oldIcon=iconScale;panelScale=nextPanel;iconScale=nextIcon;
        if(!window)return true;
        if(!Geometry(dockAnchor)){panelScale=oldPanel;iconScale=oldIcon;return false;}
        if(dragged>=0){FinishDragDiagnostics("appearance-changed");FlushDragDiagnostics();dragged=drop=pressed=-1;if(GetCapture()==window)ReleaseCapture();}
        collectionSharp.reset();collectionBackground.reset();motion.clear();
        page=std::clamp(page,0,Pages()-1);
        if(!visible)return true;
        PositionSearch();return Paint();
    }
    void EndZoom() {
        if (!zoom.active) return;
        zoom.active = false;
        motion.clear();
        if (!visible) { animationSurface.Release(); return; }
        PositionSearch();
        if (search && SearchInPanel()) PresentSearch();
        dirty = true;
        if (!Full()) {
            if (!transparent && !acrylic && !reducedMotion) {
                panelTint.Snap(tintAlpha = 1);
                const auto delay = material.State() == WidgetMaterialState::Ready ? 220 : 0;
                panelTint.Retarget(0, ui::MotionValue::Clock::now() + std::chrono::milliseconds(delay), TintFade);
                Animate();
            }
            // Commit the small foreground and request its material before
            // lowering the launchpad and revealing the Dock.
            dirty = !Paint();
            window_layer::ConfigurePopupOverlay(window, false);
        }
        animationSurface.Release();
        if (ports.visibility) ports.visibility();
    }
    void BeginZoom(const RECT& oldBounds, int previousPage) {
        if (!zoom.active) {
            zoom.screen = Full() ? final : oldBounds;
            const RECT panel = Full() ? oldBounds : final;
            const float dip = 96.f / dpi;
            zoom.panelLayout = LayoutFor((panel.right - panel.left) * dip, (panel.bottom - panel.top) * dip, false, iconScale);
            for (auto* rect : {&zoom.panelLayout.panel, &zoom.panelLayout.search, &zoom.panelLayout.add,
                               &zoom.panelLayout.maximize, &zoom.panelLayout.grid, &zoom.panelLayout.page}) {
                rect->x += (panel.left - zoom.screen.left) * dip;
                rect->y += (panel.top - zoom.screen.top) * dip;
            }
            zoom.screenLayout = MaximizedLayoutFor(zoom.screen, dpi, false, iconScale);
            zoom.smallPage = Full() ? previousPage : page;
            zoom.largePage = Full() ? page : previousPage;
            zoom.value = Full() ? 0.f : 1.f;
            zoom.active = true;
        }
    }
    void StartZoomClock() {
        // Reverse at the last frame actually shown, not at an assumed end.
        zoom.progress.Snap(zoom.value);
        const float remaining = Full() ? 1.f - zoom.value : zoom.value;
        const int duration = static_cast<int>((Full() ? 360 : 320) * std::sqrt(remaining));
        zoom.progress.Retarget(Full() ? 1.f : 0.f, ui::MotionValue::Clock::now(),
                               std::chrono::milliseconds(std::max(90, duration)));
    }
    bool SetMaximized(bool next, bool userGesture = false){
        if constexpr(FullScreenOnly) { maximized = !compact; return true; }
        if constexpr(!MaximizeAvailable)return true;
        if(compact||maximized==next)return true;
        const RECT oldBounds = final;
        const int previousPage = page;
        maximized=next;
        if(!window)return true;
        if(!Geometry(dockAnchor)){maximized=!next;Geometry(dockAnchor);return false;}
        if(dragged>=0){FinishDragDiagnostics("maximize-changed");FlushDragDiagnostics();dragged=drop=pressed=-1;if(GetCapture()==window)ReleaseCapture();}
        collectionSharp.reset();collectionBackground.reset();motion.clear();
        hoverKind=HitKind::None;hover=-1;
        page=std::clamp(page,0,Pages()-1);
        if (zoom.active) page = std::clamp(Full() ? zoom.largePage : zoom.smallPage, 0, Pages() - 1);
        // A restored panel must release the full-screen backing allocations.
        // Recomposition keeps the last native frame until the new one is ready.
        animationSource.reset();
        animationCanvas.reset();
        animationBitmap = {};
        if (!zoom.active) animationSurface.Release();
        hitSurface.Release();
        bitmap = {};
        if(!visible)return true;
        panelTint.Snap(tintAlpha = 0);
        // A staged opening may still be using the old size and old material.
        stage = stageForeground = stageHandoff = false;
        timeline.clear();
        timelineSprings.clear();
        started = true;
        presenceMoving = false;
        presence = spreadX = spreadY = {1, 0};
        if ((userGesture || zoom.active) && !reducedMotion && !collectionView && !renaming)
            BeginZoom(oldBounds, previousPage);
        else EndZoom();
        if (CoversScreen()) window_layer::ConfigurePopupOverlay(window, true);
        PositionSearch();
        if (search && SearchInPanel()) PresentSearch();
        if (ports.pageChanged) ports.pageChanged();
        bool painted = Paint();
        if (zoom.active) {
            if (painted) {
                // Do not count first-frame resource allocation as animation time.
                StartZoomClock();
                Animate();
            } else {
                EndZoom();
                painted = Paint();
            }
        }
        if (!CoversScreen()) window_layer::ConfigurePopupOverlay(window, false);
        if (ports.visibility) ports.visibility();
        return painted;
    }
    bool Show(RECT dockBounds, bool nextFrosted, bool nextTransparent, bool prepareOnly, dock::Edge edge, bool nextAcrylic) {
        if (!Create()) return false;
        if (prepareOnly && (visible || closing)) return true;
        if (!prepareOnly && window) KillTimer(window, IdleReleaseTimer);
        FinishDragDiagnostics("reopened");
        FlushDragDiagnostics();
        frosted = nextFrosted;
        transparent = nextTransparent;
        acrylic = nextAcrylic;
        if (!UsesGlass() && material.State() != WidgetMaterialState::Detached) {
            material.Detach();
            materialNeedsReattach = false;
            lastMaterial = {};
        }
        dockEdge = edge;
        BOOL animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        reducedMotion = !animate;
        if(!Geometry(dockBounds))return false;
        if (prepareOnly) {
            // Inventory and shared icons can be ready before the first click.
            // The panel's large drawing and capture resources belong to Show.
            Refresh();
            return true;
        }
        if (materialNeedsReattach) {
            material.Detach();
            materialNeedsReattach = false;
            lastMaterial = {};
        }
        if (!canvas) canvas = std::make_unique<WidgetCanvas>();
        openingPainted = false;
        // Reopened while still closing on the glass: continue from where the close
        // is now, on a fresh opening timeline (the close's must not play on).
        const bool resume = UsesGlass() && closing && closeStage && !reducedMotion &&
                            material.State() == WidgetMaterialState::Ready;
        // Continue from the state the glass shows at the next refresh, not from the
        // springs here, which trail the screen by a frame or two.
        const double ahead = resume ? RefreshMs() : 0;
        if (resume) TimelineState(ahead, spreadX, spreadY, presence);
        timeline.clear();
        timelineSprings.clear();
        closeStage = pendingClose = false;
        if (!closing) {
            query.clear();
            typed.clear();
            page = 0;
            presence = {};
            glassMix.Snap(backdrop = reducedMotion ? 1.f : 0.f);
            spreadX = {DropletX, 0};
            spreadY = {DropletY, 0};
            motion.clear();
        } else {
            if (Full()) {
                presence.velocity = std::max(0.f, presence.velocity);
                if (!resume) glassMix.Snap(backdrop);
            }
            AimSink(spreadX.value, false);  // reopened mid-close: continue from here
        }
        if (presence.value <= 0) {
            sinkSpreadFrom = DropletX; sinkSpreadTo = 1; sinkFrom = OpenDrop; sinkTo = 0;
        }
        // Fullscreen changes only the content transform, never the window.
        if (Full() || transparent) spreadX = spreadY = {1, 0};
        presentedOpacity = -1;
        closing = false;
        pressed = dragged = drop = -1;
        Refresh();
        visible = true;
        if (reducedMotion) { presence = {1, 0}; spreadX = spreadY = {1, 0}; }
        // The grid can open immediately even if capture is still starting.
        holdUntil = Full() ? 0 : AnimationSeconds() + .12;
        started = reducedMotion || (transparent && !Full());
        // With warm glass the stage starts now, during the invisible hold, so its
        // one-off set-up (content upload, buffers, sampled scene) never costs a
        // frame of the visible motion.
        stage = UsesGlass() && !started && (!Full() || presence.value == 0) &&
                material.State() == WidgetMaterialState::Ready;
        stageForeground = stageHandoff = false;
        if (resume) started = stage = true;  // the glass is live: no hold
        if (Full() && stage) glassMix.Snap(backdrop = 1.f);
        presenceMoving = !started || resume;
        searchShown = searchMasked = false;
        if (search) ShowWindow(search, SW_HIDE);
        // Initialize the native edit and its first bitmap before any opening
        // frame is visible, instead of blocking the spring's last frame.
        const bool painted = PrepareSearch() && Paint();
        if (!painted) { DestroySearch(); Finish(); return false; }
        if (!SetFullscreenOverlay(window, CoversScreen() ? MonitorFromRect(&final, MONITOR_DEFAULTTONEAREST) : nullptr)) {
            DestroySearch(); Finish(); return false;
        }
        openingPainted = true;
        if (resume) { BuildTimeline(false, ahead); Compose(); }
        window_layer::ConfigurePopupOverlay(window, Full());
        SetWindowPos(window, Full() ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        // SW_SHOW can activate the window by itself when this process already
        // owns the foreground, so snapshot the displaced app first.
        foregroundLease.Record(window);
        ShowWindow(window, SW_SHOW);
        foregroundLease.Activate();
        if (!reducedMotion && search) {
            // Show and activate the (still blank) live EDIT now, while the
            // first frame is held: showing it at rest cost two to three frames.
            // Blank it before it is shown: it still holds the fully drawn
            // placeholder from initialization (or the last close), and DWM could show
            // that for a frame ahead of the panel.
            searchMasked = true;
            PresentSearch();
            ShowWindow(search, SW_SHOW);
            SetFocus(search);
        }
        watch = dock_sources::WatchDesktop(window, DesktopChanged);
        BeginTrace();
        if (reducedMotion && !BeginSearch()) { Hide(); return false; }
        Animate();
        if (ports.visibility) ports.visibility();
        return true;
    }
    // Closed mid-opening the panel stops growing and shrinks from where it is,
    // instead of first unfolding on to the full close size.
    void AimClose() {
        if (Full()) presence.velocity = std::min(presence.velocity, 0.f);
        closeSpread = std::min(CloseSpread, std::min(spreadX.value, spreadY.value) - .04f);
        spreadX.velocity = std::min(spreadX.velocity, 0.f);
        spreadY.velocity = std::min(spreadY.velocity, 0.f);
        AimSink(spreadX.value, true);
    }
    void Hide() {
        if (!visible) return;
        EndZoom();
        panelTint.Snap(tintAlpha = 0);
        const bool tracingDrag = dragDiagnostics.active;
        FinishDragDiagnostics("hidden");
        if (tracingDrag) FlushDragDiagnostics();
        const bool alreadyStaged = stage && stageForeground;
        stage = stageForeground = stageHandoff = false;
        closeStage = UsesGlass() && !reducedMotion && window && material.State() == WidgetMaterialState::Ready &&
                     (!Full() || alreadyStaged || (!presenceMoving && backdrop == 1.f));
        closeStageFrames = 0;
        // The close timeline is built in Compose, right before it reaches the glass:
        // the paint below can take a frame or two, and a close timed from here would
        // start behind what the glass has shown meanwhile (a visible snap back).
        pendingClose = closeStage;
        if (!closeStage) {
            timeline.clear();
            timelineSprings.clear();
            AimClose();
        }
        HideGhost();
        FreezeSearch();
        // The fullscreen search raster is already part of the last frame.
        // Reuse it when unchanged instead of painting and uploading the whole
        // grid on the input path. A sliding page has no retained bitmap yet.
        if (Full() && !dirty && !slidingPage && !renaming && !collectionMoving && dragged < 0 &&
            !bitmap.pixels.empty()) Compose();
        else Paint();
        EndPageSlide();
        visible = false;
        closing = true;
        closeFrom = presence.value;
        lastReturnOpacity = 0;
        pressed = dragged = drop = -1;
        renaming = false;
        renameTile = false;
        renameId.clear();
        if (collectionView) {
            collectionView = false;
            collectionId.clear();
            collectionTitle.clear();
            if (ports.back) ports.back();
        }
        if (GetCapture() == window) ReleaseCapture();
        dock_sources::StopWatching(watch);
        watch = 0;
        if (window) KillTimer(window, RefreshTimer);
        if (reducedMotion || !window) Finish();
        else Animate();
        if (ports.visibility) ports.visibility();
    }
    // Keep a short grace period for rapid reopening, then release panel resources.
    void Finish(bool scheduleIdleRelease = true) {
        FinishDragDiagnostics("closed");
        FlushDragDiagnostics();
        stage = stageForeground = stageHandoff = false;
        closeStage = pendingClose = false;
        timeline.clear();
        timelineSprings.clear();
        closing = false;
        visible = false;
        EndPageSlide();
        EndZoom();
        panelTint.Snap(tintAlpha = 0);
        dock_sources::StopWatching(watch);
        watch = 0;
        if (window) KillTimer(window, RefreshTimer);
        movingPress.clear();
        pressed = -1;
        pointerDown = false;
        pressedControl = {};
        if (window && GetCapture() == window) ReleaseCapture();
        clock.Pause();
        foregroundLease.Release();
        if (window) ShowWindow(window, SW_HIDE);
        SetFullscreenOverlay(window, nullptr);
        window_layer::ConfigurePopupOverlay(window, false);
        materialNeedsReattach = material.State() != WidgetMaterialState::Detached;
        reveal.Release();
        presenceMoving = false;
        hover = -1;
        hoverKind = HitKind::None;
        if (window && scheduleIdleRelease) SetTimer(window, IdleReleaseTimer, IdleReleaseDelayMs, nullptr);
        if (ports.visibility) ports.visibility();
    }
    void Stop() {
        FinishDragDiagnostics("stopped");
        FlushDragDiagnostics();
        const bool was = visible;
        visible = false;
        renaming = false;
        renameTile = false;
        renameId.clear();
        dock_sources::StopWatching(watch);
        watch = 0;
        if (window) KillTimer(window, IdleReleaseTimer);
        DestroySearch();
        Finish(false);
        material.Detach();
        materialNeedsReattach = false;
        surface.Release();
        animationSurface.Release();
        hitSurface.Release();
        animationCanvas.reset();
        animationBitmap = {};
        animationSource.reset(); searchFrame.reset();
        dropTarget.Detach();
        DestroyGhost();
        if (window) { auto old = window; window = nullptr; DestroyWindow(old); }
        canvas.reset();
        bitmap = {};
        collectionView = collectionClosing = false;
        collectionBackground.reset(); collectionSharp.reset();
        if (was && ports.visibility) ports.visibility();
    }
    void Animate() {
        if (!window || clock.Running()) return;
        lastFrame = AnimationSeconds();
        clock.Start(window, FrameMessage);
    }
    // Item targets in final-layout DIPs for the current page.
    bool StepItems(float dt) {
        const auto layout = CurrentLayout();
        const auto items = CurrentPage();
        bool moving = false;
        for (std::size_t i = 0; i < items.size(); ++i) {
            auto& m = motion[items[i].path];
            const auto cell = Cell(layout, static_cast<int>(i));
            // The ghost owns this icon until release. A spring for its hidden
            // copy would keep repainting the whole panel even inside one slot.
            if (ghostPlaced && IsDragged(items[i])) {
                m.x = {cell.x, 0};
                m.y = {cell.y, 0};
                m.scale = {1.12f, 0};
                continue;
            }
            if (!m.placed) {
                m.x = {cell.x, 0};
                m.y = {cell.y, 0};
                m.scale = {1, 0};
                m.placed = true;
            }
            const bool hovered = hoverKind == HitKind::Item && hover == static_cast<int>(i) && dragged < 0;
            moving |= m.x.Step(cell.x, dt, SlideOmega, SlideZeta, .05f, reducedMotion);
            moving |= m.y.Step(cell.y, dt, SlideOmega, SlideZeta, .05f, reducedMotion);
            moving |= m.scale.Step(IsDragged(items[i]) ? 1.12f : hovered ? 1.06f : 1.f, dt, MagnifyOmega, MagnifyZeta, .0005f,
                                   reducedMotion);
        }
        return moving;
    }
    bool Step() {
        const double now = AnimationSeconds();
        const double interval = now - lastFrame;
        const float dt = std::clamp(static_cast<float>(interval), .0005f, .05f);
        lastFrame = now;
        itemsMoving = false;
        // Closing depends only on the panel spring, so it always finishes.
        if (closing) {
            // The compositor uses absolute presentation time. Do not wait for
            // the independent UI spring to settle after the last visible frame.
            if (Full()) {
                if (closeStage && TimelineState(0, spreadX, spreadY, presence))
                    return presence.value >= CloseCutoff;
                return presence.Step(0, dt, FullCloseOmega, CloseZeta, .002f, reducedMotion)
                    && presence.value >= CloseCutoff;
            }
            spreadX.Step(closeSpread, dt, CloseOmega, CloseZeta, .002f, reducedMotion);
            spreadY.Step(closeSpread, dt, CloseOmega, CloseZeta, .002f, reducedMotion);
            return presence.Step(0, dt, CloseOmega, CloseZeta, .002f, reducedMotion);
        }
        if (!started) {
            const auto status = material.Status();
            if (!status.failed && !status.frameReady && now < holdUntil) return true;
            started = true;
            if (!stage) {
                stage = UsesGlass() && !reducedMotion && material.State() == WidgetMaterialState::Ready &&
                        (!Full() || presence.value == 0);
                stageForeground = stageHandoff = false;
            }
            if (Full() && stage) glassMix.Snap(backdrop = 1.f);
            if (stage) BuildTimeline(false);
        }
        // As the dynamic island opens: width and height spring out on their own
        // springs from a smaller droplet, with a slight overshoot, while the
        // panel fades in on a firmer spring.
        const bool spreading = spreadX.Step(1, dt, SpreadXOmega, SpreadXZeta, .001f, reducedMotion) |
                               spreadY.Step(1, dt, SpreadYOmega, SpreadYZeta, .001f, reducedMotion);
        presenceMoving = presence.Step(1, dt, Full() ? FullOpenOmega : FadeOmega, FadeZeta, .002f, reducedMotion) | spreading;
        bool moving = presenceMoving;
        moving |= AdvanceBackdrop();
        if (tintAlpha > 0) {
            const float next = panelTint.Value(ui::MotionValue::Clock::now());
            dirty |= next != tintAlpha;
            tintAlpha = next;
            moving |= next > 0;
        }
        collectionMoving = collectionExpand.Step(collectionView && !collectionClosing ? 1.f : 0.f, dt,
                                                 OpenOmega, OpenZeta, .002f, reducedMotion);
        moving |= collectionMoving;
        if (collectionClosing && !collectionMoving) { FinishCollectionClose(); dirty = true; }
        // While dragging, the grid springs to the preview order exactly as
        // before; the pointer's icon is separate and costs nothing here.
        itemsMoving = StepItems(dt);
        moving |= itemsMoving;
        if (dragged >= 0) { EdgeTurn(); moving = true; }
        return moving;
    }
    void Settle() {
        EndZoom();
        EndPageSlide();
        panelTint.Snap(tintAlpha = 0);
        if (closing) { presence = {0, 0}; spreadX = spreadY = {1, 0}; Finish(); return; }
        presence = {1, 0};
        glassMix.Snap(backdrop = 1.f);
        spreadX = spreadY = {1, 0};
        presenceMoving = false;
        started = true;
        if (collectionClosing) FinishCollectionClose();
        collectionExpand = {collectionView ? 1.f : 0.f, 0};
        collectionMoving = false;
        const auto layout = CurrentLayout();
        const auto items = CurrentPage();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto cell = Cell(layout, static_cast<int>(i));
            auto& m = motion[items[i].path];
            m.x = {cell.x, 0}; m.y = {cell.y, 0}; m.scale = {1, 0}; m.placed = true;
        }
        if (SearchReady() && !searchShown) { if (!BeginSearch()) Paint(); }
        else Paint();
    }
    // Screen rectangle for the current presence, scaled about the final centre.
    RECT Frame() const {
        if (Full()) return final;
        const int w = std::max(1, static_cast<int>(std::lround((final.right - final.left) * SpreadX())));
        const int h = std::max(1, static_cast<int>(std::lround((final.bottom - final.top) * SpreadY())));
        const float sink = Sink(SpreadX()) * static_cast<float>(dpi) / 96;
        const int x = final.left + (final.right - final.left - w) / 2;
        const int y = final.top + (final.bottom - final.top - h) / 2 + static_cast<int>(std::lround(sink));
        return {x, y, x + w, y + h};
    }
    const wchar_t* SearchPlaceholder() const {
        if (collectionView) return dock_ui::Text(L"搜索当前收纳", L"搜尋目前收納", L"Search this collection");
        return Full() ? dock_ui::Text(L"搜索", L"搜尋", L"Search") :
            dock_ui::Text(L"搜索桌面项目", L"搜尋桌面項目", L"Search desktop items");
    }
    void DrawHeaderControl(WidgetRect bounds, bool hot, float alpha);
    void DrawContent();
    // Animate shared entries from their old cells to their new ones. Only
    // entries that enter or leave the page need a fade. The two pages can
    // have different row counts or even no entries in common.
    template<class Visit> void VisitZoomTiles(Visit visit) const;
    void DrawZoomGrid();
    const dock::Entry* ZoomEntryAt(float x, float y) const;
    void DrawItem(const dock::Entry& entry, std::size_t index, const Layout& layout, float s, bool floating);
    void DrawPageSlide(const Layout& layout);
    void DrawTile(const dock::Entry& entry, WidgetRect cell, float base, float icon, float s, float alpha, bool floating);
    bool PaintZoom();
    // Renders the full-size content, then composes it.
    bool Paint(bool pageFrame = false);
    // Resample one retained frame, so icons and text move with the outer frame.
    bool Compose();
    bool CanSlidePage() const;
    void EndPageSlide();
    void MovePage(float target, ui::MotionValue::TimePoint now, ui::MotionValue::Duration duration);
    void SelectPage(int next);
    void Turn(int delta);
    void ScrollPages(int delta);
    bool DrawPagingFrame();
    // While dragging, resting near a grid edge turns the page.
    void EdgeTurn();
    void UpdateDrop();
    void BeginDrag(float x, float y);
    bool DragOutOfCollection();
    void EndDrag(bool commit, const char* outcome);
    // Native search field: an owned layered EDIT composited above the glass,
    // keeping selection, clipboard and IME (as the organizer search does).
    bool PrepareSearch();
    bool BeginSearch();
    void FreezeSearch();
    void DestroySearch();
    void PositionSearch();
    void RequestSearchPaint(bool resetCaret = false);
    // The search field's text (placeholder, typing, caret) is always drawn by
    // the panel itself, in the same picture as the field and the add button.
    // The live EDIT stays blank and only takes input. Handing its pixels over
    // to the EDIT window once the opening settled made the field change subtly
    // apart from the panel. Renaming a collection still shows the EDIT.
    bool SearchInPanel() const;
    bool PresentSearch();
    std::wstring SearchText() const {
        std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(search)) + 1, L'\0');
        text.resize(static_cast<std::size_t>(GetWindowTextW(search, text.data(), static_cast<int>(text.size()))));
        return text;
    }
    void OpenEntry(const dock::Entry& entry) {
        const auto value = entry; // callbacks can replace the current entries
        if (!value.collection) Hide();
        if (ports.open) Modal([&] { ports.open(value); });
    }
    void OpenFirst() {
        const auto items = PageEntries();
        if (!items.empty()) OpenEntry(items.front());
    }
    void Escape() {
        if (collectionView && !compact && (!query.empty() || !typed.empty())) {
            typed.clear();
            if (search) SetWindowTextW(search, L"");
            else { query.clear(); page = 0; Filter(); Animate(); Paint(); }
        } else if (collectionView && ports.back) Modal([&] { ports.back(); });
        else Hide();
    }
    static LRESULT CALLBACK SearchProcedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Impl*>(GetPropW(hwnd, L"IceLaunchpadSearch"));
        if (!self) return DefWindowProcW(hwnd, message, w, l);
        const auto original = self->searchProcedure;
        if (message == PresentSearchMessage) {
            self->searchPaintPending = false;
            // Still blank under the opening glide: focus and caret changes wait for
            // the hand-off, which presents anyway; only typed text redraws now.
            if (self->searchMasked && self->presenceMoving && self->SearchText() == self->presentedText) return 0;
            if (self->searchShown || self->searchMasked) self->PresentSearch();
            return 0;
        }
        if (message == WM_TIMER && w == CaretTimer) { self->caretVisible = !self->caretVisible; self->RequestSearchPaint(); return 0; }
        if (message == WM_PAINT) { PAINTSTRUCT paint{}; BeginPaint(hwnd, &paint); EndPaint(hwnd, &paint); self->RequestSearchPaint(); return 0; }
        if (message == WM_ERASEBKGND) return 1;
        // Enter/Escape were handled on key-down. Their queued characters must
        // not edit the restored search text after ending an inline rename.
        if (message == WM_CHAR && (w == L'\r' || w == VK_ESCAPE)) return 0;
        if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) {
            self->ScrollPages((message == WM_MOUSEHWHEEL ? 1 : -1) * GET_WHEEL_DELTA_WPARAM(w));
            return 0;
        }
        if (message == WM_IME_STARTCOMPOSITION) self->composing = true;
        if (message == WM_IME_ENDCOMPOSITION) self->composing = false;
        if (message == WM_KEYDOWN && !self->composing) {
            if (self->renaming) {
                if (w == VK_ESCAPE) { self->EndRename(false); return 0; }
                if (w == VK_RETURN) { self->EndRename(true); return 0; }
            } else {
                if (w == VK_ESCAPE) { self->Escape(); return 0; }
                if (w == VK_RETURN) { self->OpenFirst(); return 0; }
                if (w == VK_PRIOR || w == VK_NEXT) { self->Turn(w == VK_PRIOR ? -1 : 1); return 0; }
            }
        }
        const auto result = CallWindowProcW(original, hwnd, message, w, l);
        if (message == WM_NCDESTROY) { KillTimer(hwnd, CaretTimer); RemovePropW(hwnd, L"IceLaunchpadSearch"); return result; }
        if (self->search != hwnd) return result;
        switch (message) {
        case WM_CHAR: case WM_SETTEXT: case WM_PASTE: case WM_CUT: case WM_CLEAR: case WM_UNDO:
        case EM_REPLACESEL: case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION: {
            if (self->renaming) break;
            const auto next = OrganizerUtf8(self->SearchText());
            if (!self->preparingSearch && next != self->query) {
                self->EndZoom();
                self->query = next; self->page = 0; self->Filter(); self->Animate(); self->Paint();
            }
            break;
        }
        default: break;
        }
        switch (message) {
        case WM_SETTEXT: case WM_SETFONT: case WM_SIZE: case WM_SETFOCUS: case WM_KILLFOCUS:
        case WM_CHAR: case WM_KEYDOWN: case WM_KEYUP: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case EM_SETSEL: case EM_REPLACESEL: case WM_CUT: case WM_PASTE: case WM_CLEAR: case WM_UNDO:
        case WM_IME_STARTCOMPOSITION: case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION:
            self->RequestSearchPaint(true);
            break;
        case WM_MOUSEMOVE: if (w & MK_LBUTTON) self->RequestSearchPaint(true); break;
        default: break;
        }
        return result;
    }
    // Pointer in final-layout DIPs.
    float ClientX(LONG px) const {
        const auto pose = RevealPose();
        return (px * 96.f / dpi - pose.x) / (Scale() * pose.scale);
    }
    float ClientY(LONG px) const {
        const auto pose = RevealPose();
        return (px * 96.f / dpi - pose.y) / (Scale() * pose.scale);
    }
    float LayoutX(LPARAM l) const { return ClientX(GET_X_LPARAM(l)); }
    float LayoutY(LPARAM l) const { return ClientY(GET_Y_LPARAM(l)); }
    HitResult HitAt(LPARAM data) const {
        if (collectionClosing || (collectionView && collectionExpand.value < .95f)) return {};
        if (zoom.active) {
            const auto layout = PresentedLayout();
            const float x = LayoutX(data), y = LayoutY(data);
            if constexpr (MaximizeAvailable) {
                if (Inside(layout.maximize, x, y) || Inside(zoom.screenLayout.maximize, x, y) || Inside(zoom.panelLayout.maximize, x, y))
                    return {HitKind::Maximize, -1};
            }
            if (Inside(layout.add, x, y)) return {HitKind::Add, -1};
            return Hit(layout, 0, page, Pages(), x, y);
        }
        const auto layout = CurrentLayout();
        const float x = LayoutX(data), y = LayoutY(data);
        if (slidingPage && Inside(layout.grid, x, y)) {
            const float shift = (page - presentedPage) * layout.grid.width;
            const auto hit = Hit(layout, CurrentPage().size(), page, Pages(), x - shift, y, collectionView);
            return hit.kind == HitKind::Item ? hit : HitResult{};
        }
        return Hit(layout, CurrentPage().size(), page, Pages(), x, y, collectionView);
    }
    void Modal(const std::function<void()>& action) {
        modal = true;
        action();
        modal = false;
        if (visible) SetFocus((compact && collectionView) || (!searchShown && !searchMasked) ? window : search);
    }
    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->window = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, w, l);
        switch (message) {
        case WM_CANCELMODE:
            if(window_layer::Suppressed(hwnd)) {
                self->HideGhost();self->FreezeSearch();self->pressed=self->dragged=self->drop=-1;
                self->Finish();self->material.Detach();
                if(self->ports.visibility)self->ports.visibility();
                return 0;
            }
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: { PAINTSTRUCT paint{}; BeginPaint(hwnd, &paint); EndPaint(hwnd, &paint); return 0; }
        case WM_ACTIVATE:
            if (self->compact && LOWORD(w) == WA_INACTIVE && self->visible && !self->modal && !self->renaming && self->dragged < 0) {
                const auto next = reinterpret_cast<HWND>(l);
                wchar_t name[64]{}; GetClassNameW(next, name, 64);
                if (GetWindow(next, GW_OWNER) != hwnd && wcscmp(name, lume::window_ids::WidgetMenuClass) != 0) self->Hide();
            }
            break;
        case WM_ACTIVATEAPP:
            // Another program took the foreground (the desktop included).
            if (!w && self->visible && !self->modal &&
                !(self->ports.shellMenuPending && self->ports.shellMenuPending())) self->Hide();
            return 0;
        case WM_TIMER:
            if (w == IdleReleaseTimer) {
                KillTimer(hwnd, IdleReleaseTimer);
                self->ReleaseIdleResources();
                return 0;
            }
            if (w == SearchTimer) {
                KillTimer(hwnd, SearchTimer);
                self->searchTimerPending = false;
                if (self->SearchReady() && !self->searchShown) self->BeginSearch();
                return 0;
            }
            if (w == RefreshTimer) {
                KillTimer(hwnd, RefreshTimer);
                if (self->visible && (self->presenceMoving || self->zoom.active || self->slidingPage)) {
                    SetTimer(hwnd, RefreshTimer, 100, nullptr);
                    return 0;
                }
                if (self->visible) {
                    self->Refresh();
                    if (self->dragged < 0) { self->Animate(); self->Paint(); }
                }
                return 0;
            }
            break;
        case FrameMessage: {
            // A frame queued for an earlier run (before Pause/Start on another
            // target) must not advance the current animation ahead of its own
            // vblank.
            if (!self->clock.Matches(w)) return 0;
            // A drag or fullscreen grid paint can span several refreshes.
            // Keep the clock latched until returning so a pending stream of
            // frame messages cannot starve clicks or a rapid reversal.
            const bool holdFrame = self->dragged >= 0 || self->zoom.active || self->slidingPage;
            if (!holdFrame) self->clock.Consumed();
            auto consumeFrame = ScopeExit([self, holdFrame] {
                if (holdFrame) self->clock.Consumed();
            });
            if (!self->visible && !self->closing) { self->clock.Pause(); return 0; }
            if (self->slidingPage && self->DrawPagingFrame()) return 0;
            if (self->zoom.active) {
                const auto now = ui::MotionValue::Clock::now();
                self->zoom.value = self->zoom.progress.Value(now);
                if (self->zoom.progress.Active(now) && self->PaintZoom()) return 0;
                self->EndZoom();
            }
            const double traceStarted = self->dragDiagnostics.active ? ui_stall::Now() : 0;
            auto traceSample = ScopeExit([self, traceStarted] {
                if (traceStarted) self->RecordDragSample(DragSample::Frame, ui_stall::Now() - traceStarted);
            });
            if (traceStarted) self->RecordDragFrame(traceStarted);
            // A refresh deferred by a drag lands as soon as it ends.
            if (self->refreshPending && self->dragged < 0 && !self->presenceMoving) {
                self->refreshPending = false; self->Refresh(); self->Animate(); self->dirty = true;
            }
            self->TraceFrame();
            const bool moving = self->Step();
            if (self->closing && !moving && self->presence.value < CloseCutoff) {
                self->presence = {};
                self->Finish();
                return 0;
            }
            if (self->closing && self->Full()) self->FadeDesktopBars();
            // Only item motion and drags need a re-render; the open/close spring
            // just recomposes the retained frame. A drag repaints only when the
            // gap moves: its icon lives in the ghost window. Other repaints
            // (icons that finished loading, desktop changes) wait until the
            // opening has settled: a full re-render costs a frame or two and
            // showed as a stop in the middle of the glide.
            const bool opening = self->presenceMoving && !self->closing;
            if (self->itemsMoving || self->collectionMoving || (self->dirty && !opening)) {
                if (self->Paint()) self->dirty = false;
            }
            else if (self->dragged < 0) self->Compose();
            if (!moving && !self->closing) {
                self->ReportOpen();
                // One more frame: the glass drops the content it drew while staged.
                if (self->stageHandoff) return 0;
                self->clock.Pause();
                if (self->refreshPending && self->dragged < 0) {
                    // A refresh held back during the opening: its entries may move, so animate.
                    self->refreshPending = false; self->dirty = false;
                    self->Refresh(); self->Animate(); self->Paint();
                    return 0;
                }
                if (self->dirty) { self->dirty = false; self->Paint(); }
            }
            if (self->SearchReady() && !self->searchShown && !self->searchTimerPending)
                self->searchTimerPending = SetTimer(hwnd, SearchTimer, static_cast<UINT>(SearchSettleSeconds * 1000), nullptr) != 0;
            return 0;
        }
        case WM_CHAR:
            // Typed before the search field appears (during the opening spring).
            if (self->searchMasked && self->search && w >= 32) { SendMessageW(self->search, WM_CHAR, w, l); return 0; }
            if (!self->searchShown && self->visible && w >= 32) { self->typed.push_back(static_cast<wchar_t>(w)); self->Paint(); }
            return 0;
        case WM_CTLCOLOREDIT:
            if (self->search && reinterpret_cast<HWND>(l) == self->search) {
                const auto dc = reinterpret_cast<HDC>(w);
                SetTextColor(dc, RGB(255, 255, 255));
                SetBkColor(dc, self->matte);
                SetDCBrushColor(dc, self->matte);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            break;
        case WM_MOUSEMOVE: {
            if (!self->visible) return 0;
            const float x = self->LayoutX(l), y = self->LayoutY(l);
            const double traceStarted = ui_stall::HasLogPath() && self->pressed >= 0 && (w & MK_LBUTTON) ? ui_stall::Now() : 0;
            auto traceSample = ScopeExit([self, traceStarted, x, y] {
                if (traceStarted) self->RecordDragSample(DragSample::Pointer, ui_stall::Now() - traceStarted, x, y);
                self->FlushDragDiagnostics();
            });
            if (self->pressed >= 0 && (w & MK_LBUTTON) && self->query.empty()) {
                const POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                const int threshold = MulDiv(static_cast<int>(DragThreshold), static_cast<int>(self->dpi), 96);
                if (self->dragged < 0 && (std::abs(point.x - self->pressPoint.x) > threshold ||
                                          std::abs(point.y - self->pressPoint.y) > threshold))
                    self->BeginDrag(x, y);
                if (self->dragged >= 0) {
                    self->dragX = x;
                    self->dragY = y;
                    POINT screen{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                    ClientToScreen(hwnd, &screen);
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    const POINT inside{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                    // Leaving the panel towards the Dock hands the drop to it.
                    const bool wasOutside = self->outside;
                    self->outside = !PtInRect(&client, inside) && self->ports.dragOutside && self->ports.dragOutside(screen);
                    if (!wasOutside && self->outside) {
                        // The Dock owns the insertion gap now; collapse the panel's
                        // own slot so the grid does not keep a stale preview.
                        self->drop = self->dragged;
                        self->previewOrder.clear();
                        self->dropCollectionId.clear();
                        self->Animate();
                    }
                    // Leaving it sideways or upwards drags the file to other
                    // programs, as from the desktop; downwards stays for the Dock.
                    RECT frame{};
                    GetWindowRect(hwnd, &frame);
                    if (!self->compact && !self->outside && !PtInRect(&client, inside) && screen.y < frame.bottom) {
                        const auto entry = self->shown[static_cast<std::size_t>(self->dragged)];
                        const auto path = OrganizerWide(entry.path);
                        if (wasOutside && self->ports.leaveOutside) self->ports.leaveOutside();
                        self->EndDrag(false, "shell-drag");
                        self->pressed = -1;
                        if (GetCapture() == hwnd) ReleaseCapture();
                        // Dragging out of a collection also returns the item to
                        // the flat grid before the shell drag starts.
                        if (self->collectionView && self->ports.removeFromCollection &&
                            !self->ports.removeFromCollection(entry)) { self->Paint(); return 0; }
                        // Close first so windows behind the panel can take the drop.
                        self->Hide();
                        if (traceStarted) self->RecordDragSample(DragSample::Pointer, ui_stall::Now() - traceStarted, x, y);
                        self->FlushDragDiagnostics();
                        DragPathsOut(hwnd, {path});
                        return 0;
                    }
                    if (wasOutside && !self->outside && self->ports.leaveOutside) self->ports.leaveOutside();
                    if (!self->compact && self->collectionView && !self->collectionClosing && !self->outside &&
                        PtInRect(&client, inside) && !Inside(self->CurrentLayout().grid, x, y)) {
                        if (self->DragOutOfCollection()) { self->Paint(); return 0; }
                    }
                    if (!self->outside) self->UpdateDrop();
                    // Only a crossing changes the panel; the pointer's icon lives
                    // in its own window and the gap springs repaint themselves.
                    if (wasOutside != self->outside) { self->dirty = true; self->Paint(); }
                    self->MoveGhost();
                    return 0;
                }
            }
            // Hover effects wait until the panel has opened; while it springs
            // open, a resting pointer must not force re-renders.
            const auto hit = self->started && !self->presenceMoving && !self->zoom.active && !self->slidingPage ?
                self->HitAt(l) : HitResult{};
            if (hit.kind != self->hoverKind || hit.index != self->hover) {
                self->hoverKind = hit.kind;
                self->hover = hit.index;
                self->Animate();
                self->Paint();
            }
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (self->dragged < 0) { self->hoverKind = HitKind::None; self->hover = -1; self->Animate(); self->Paint(); }
            return 0;
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            self->ScrollPages((message == WM_MOUSEHWHEEL ? 1 : -1) * GET_WHEEL_DELTA_WPARAM(w));
            return 0;
        case WM_LBUTTONDOWN: {
            if (!self->visible) return 0;
            const auto hit = self->HitAt(l);
            self->movingPress.clear();
            if (self->zoom.active && hit.kind == HitKind::None) {
                if (const auto* entry = self->ZoomEntryAt(self->LayoutX(l), self->LayoutY(l)))
                    self->movingPress = entry->path;
            }
            self->pressedControl = hit;
            self->pointerDown = true;
            self->pressed = hit.kind == HitKind::Item ? self->page * self->PageSize() + hit.index : -1;
            self->pressPoint = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (self->pressed >= 0 || !self->movingPress.empty()) SetCapture(hwnd);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!self->visible || !self->pointerDown) return 0;
            self->pointerDown = false;
            const auto control = self->pressedControl;
            self->pressedControl = {};
            if (!self->movingPress.empty()) {
                const auto path = std::exchange(self->movingPress, {});
                if (GetCapture() == hwnd) ReleaseCapture();
                if (std::abs(GET_X_LPARAM(l) - self->pressPoint.x) >= GetSystemMetrics(SM_CXDRAG) ||
                    std::abs(GET_Y_LPARAM(l) - self->pressPoint.y) >= GetSystemMetrics(SM_CYDRAG)) return 0;
                // Resolve the pressed entry by identity, never by its new slot.
                const auto found = std::find_if(self->shown.begin(), self->shown.end(),
                    [&](const auto& entry) { return entry.path == path; });
                if (found != self->shown.end()) self->OpenEntry(*found);
                return 0;
            }
            const double traceStarted = self->dragDiagnostics.active ? ui_stall::Now() : 0;
            auto traceSample = ScopeExit([self, traceStarted] {
                if (traceStarted) self->RecordDragSample(DragSample::Release, ui_stall::Now() - traceStarted);
                self->FlushDragDiagnostics();
            });
            if (!self->compact && self->collectionView && !self->outside && self->dragged >= 0 && self->ports.removeFromCollection) {
                if (!Inside(self->CurrentLayout().grid, self->dragX, self->dragY)) {
                    const auto entry = self->shown[static_cast<std::size_t>(self->dragged)];
                    self->EndDrag(false, "leave-collection");
                    if (GetCapture() == hwnd) ReleaseCapture();
                    if (self->ports.removeFromCollection(entry)) self->FinishCollectionClose();
                    self->Paint();
                    return 0;
                }
            }
            const int pressed = self->pressed;
            self->pressed = -1;
            if (self->dragged >= 0 && self->outside) {
                const auto entry = self->shown[static_cast<std::size_t>(self->dragged)];
                POINT screen{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ClientToScreen(hwnd, &screen);
                self->outside = false;
                self->EndDrag(false, "dock-drop");
                if (GetCapture() == hwnd) ReleaseCapture();
                if (self->collectionView && self->ports.removeFromCollection &&
                    !self->ports.removeFromCollection(entry)) { self->Paint(); return 0; }
                if (self->collectionClosing) self->FinishCollectionClose();
                if (self->ports.dropOutside) self->ports.dropOutside(entry, screen);
                self->Paint();
                return 0;
            }
            if (self->dragged >= 0) {
                // End the drag before releasing capture, whose notification cancels drags.
                self->EndDrag(true, "commit");
                if (GetCapture() == hwnd) ReleaseCapture();
                self->Paint();
                return 0;
            }
            if (GetCapture() == hwnd) ReleaseCapture();
            if (!self->compact && self->collectionView &&
                Inside(self->CurrentLayout().search, self->LayoutX(l), self->LayoutY(l))) {
                if (self->SearchReady()) self->BeginSearch();
                if (self->searchShown) SetFocus(self->search);
                return 0;
            }
            const auto hit = self->HitAt(l);
            const bool sameControl = hit.kind == control.kind && hit.index == control.index &&
                std::abs(GET_X_LPARAM(l) - self->pressPoint.x) < GetSystemMetrics(SM_CXDRAG) &&
                std::abs(GET_Y_LPARAM(l) - self->pressPoint.y) < GetSystemMetrics(SM_CYDRAG);
            if (hit.kind != HitKind::Item && !sameControl) return 0;
            if (!self->compact && self->collectionView && hit.kind == HitKind::None &&
                self->ports.back) {
                self->Modal([&] { self->ports.back(); });
                return 0;
            }
            if (hit.kind == HitKind::Previous || hit.kind == HitKind::Next) self->Turn(hit.kind == HitKind::Previous ? -1 : 1);
            else if (hit.kind == HitKind::Page) self->Turn(hit.index - self->page);
            else if (hit.kind == HitKind::Back && self->ports.back) self->Modal([&] { self->ports.back(); });
            else if (hit.kind == HitKind::Item) {
                const auto items = self->PageEntries();
                const int index = self->page * self->PageSize() + hit.index;
                if (index == pressed && hit.index >= 0 && static_cast<std::size_t>(hit.index) < items.size())
                    self->OpenEntry(items[static_cast<std::size_t>(hit.index)]);
            } else if (hit.kind == HitKind::Maximize) {
                const bool next = !self->maximized;
                if (self->SetMaximized(next, true) && self->ports.maximized) self->ports.maximized(next);
            } else if (hit.kind == HitKind::Add && self->ports.add) {
                const auto layout = self->PresentedLayout();
                const float scale = static_cast<float>(self->dpi) / 96;
                POINT point{static_cast<LONG>(layout.add.x * scale), static_cast<LONG>((layout.add.y + layout.add.height + 4) * scale)};
                ClientToScreen(hwnd, &point);
                self->Modal([&] { self->ports.add(point); });
            } else if (hit.kind == HitKind::None && self->Full() &&
                       !Inside(self->PresentedLayout().search, self->LayoutX(l), self->LayoutY(l)) &&
                       !(self->slidingPage && Inside(self->PresentedLayout().grid, self->LayoutX(l), self->LayoutY(l)))) {
                self->Hide();
            } else if (self->search) SetFocus(self->search);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (self->dragged >= 0 && reinterpret_cast<HWND>(l) != hwnd) {
                if (self->outside && self->ports.leaveOutside) self->ports.leaveOutside();
                self->outside = false;
                self->EndDrag(false, "capture-lost");
                self->Paint();
                self->FlushDragDiagnostics();
            }
            self->pressed = -1;
            self->pressedControl = {};
            self->movingPress.clear();
            self->pointerDown = false;
            return 0;
        case WM_RBUTTONUP: {
            if (!self->visible || self->dragged >= 0) return 0;
            if (self->zoom.active) {
                const auto* target = self->ZoomEntryAt(self->LayoutX(l), self->LayoutY(l));
                if (target && self->ports.context) {
                    const auto entry = *target;
                    POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                    ClientToScreen(hwnd, &point);
                    self->Modal([&] { self->ports.context(entry, point); });
                }
                return 0;
            }
            const auto hit = self->HitAt(l);
            const auto items = self->PageEntries();
            if (hit.kind == HitKind::Item && hit.index >= 0 && static_cast<std::size_t>(hit.index) < items.size() && self->ports.context) {
                POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ClientToScreen(hwnd, &point);
                const auto entry = items[static_cast<std::size_t>(hit.index)];
                self->Modal([&] { self->ports.context(entry, point); });
            }
            else if (self->compact && self->ports.backgroundContext) {
                POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ClientToScreen(hwnd, &point);
                self->Modal([&] { self->ports.backgroundContext(point); });
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                if (self->dragged >= 0) { ReleaseCapture(); return 0; }
                self->Escape();
                return 0;
            }
            if (w == VK_PRIOR || w == VK_LEFT) { self->Turn(-1); return 0; }
            if (w == VK_NEXT || w == VK_RIGHT) { self->Turn(1); return 0; }
            break;
        case DesktopChanged:
            // Coalesce bursts of shell notifications into one re-read.
            if (self->visible && (l & SHCNE_UPDATEIMAGE) && self->ports.refreshIcons) self->ports.refreshIcons();
            if (self->visible) SetTimer(hwnd, RefreshTimer, 300, nullptr);
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            if (self->visible) { self->Hide(); self->Finish(); }
            self->ReleaseIdleResources();
            return 0;
        case WM_CLOSE: self->Hide(); return 0;
        case IceLaunchpadPanelReadyMessage: {
            const auto now = ui::MotionValue::Clock::now();
            if (self->visible && !self->CoversScreen() && self->panelTint.Value(now) == 1.f) {
                self->panelTint.Snap(0);
                self->tintAlpha = 0;
                self->dirty = true;
                self->Animate();
            }
            return 0;
        }
        case IceMaterialStatusChangedMessage:
            if (self->visible && self->CoversScreen()) {
                // A backdrop transition normally only re-composes the retained
                // frame. The ready notification can also arrive after it settled.
                self->dirty |= self->reducedMotion || self->collectionView || self->zoom.active;
                self->Animate();
            }
            return 0;
        case LumeAcrylicChangedMessage:
            if(self->acrylic&&self->visible)self->Paint();
            return 0;
        case WM_NCDESTROY:
            SetFullscreenOverlay(hwnd, nullptr);
            ForgetAcrylicWindow(hwnd);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (self->window == hwnd) self->window = nullptr;
            break;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
};

}  // namespace lume::platform::windows
