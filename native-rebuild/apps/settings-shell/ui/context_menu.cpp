#include "apps/settings-shell/ui/context_menu.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/widgets/widget_popover_art.h"
#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/menu_bar/menu_bar_motion.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace lume::remake {
namespace {
using Entry = IceWidgetMenu::Entry;
using Role = IceWidgetMenu::Role;
using Entries = std::vector<Entry>;
namespace window_layer = platform::windows::window_layer;
namespace menu_motion = platform::windows::menu_bar_motion;
constexpr wchar_t MenuClass[] = L"Lume.Remake.ContextMenu.v1";
constexpr UINT_PTR MaterialStartTimer = 0x43D3;
constexpr float Shadow = 10.f, Padding = 5.f, RowHeight = 30.f, SeparatorHeight = 10.f;
constexpr float LabelLeft = Shadow + 50.f, LabelRight = Shadow + 14.f;
constexpr float ArrowWidth = 15.f, ValueGap = 16.f, MaxValueWidth = 138.f;
constexpr double OpenDuration = 165., CloseDuration = 95., HoverDuration = 105.;
double Now() { return static_cast<double>(GetTickCount64()); }
float Ease(float value) {
    value = std::clamp(value, 0.f, 1.f);
    return 1.f - std::pow(1.f - value, 3.f);
}
bool AnimationsEnabled() {
    BOOL client = TRUE, menu = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &client, 0);
    SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &menu, 0);
    return client && menu;
}
bool HighContrast() {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}
D2D1_COLOR_F SystemColor(int index) {
    const COLORREF value = GetSysColor(index);
    return D2D1::ColorF(GetRValue(value) / 255.f, GetGValue(value) / 255.f,
        GetBValue(value) / 255.f);
}
D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float amount) {
    return {a.r + (b.r - a.r) * amount, a.g + (b.g - a.g) * amount,
        a.b + (b.b - a.b) * amount, a.a + (b.a - a.a) * amount};
}
UINT MonitorDpi(HMONITOR monitor, HWND owner) {
    UINT dpi = GetDpiForWindow(owner);
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using GetMonitorDpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        auto getDpi = reinterpret_cast<GetMonitorDpi>(GetProcAddress(shcore, "GetDpiForMonitor"));
        UINT x = 0, y = 0;
        if (getDpi && SUCCEEDED(getDpi(monitor, 0, &x, &y)) && x) dpi = x;
        FreeLibrary(shcore);
    }
    return dpi ? dpi : 96;
}

class ContextMenu;
thread_local ContextMenu* activeMenu = nullptr;

class ContextMenu final {
    struct Level {
        ContextMenu* session = nullptr;
        const Entries* entries = nullptr;
        std::size_t depth = 0;
        HWND hwnd = nullptr;
        SettingsCanvas canvas;
        platform::windows::LayeredSurface surface;
        platform::windows::LayeredSurface inputSurface;
        platform::windows::WidgetMaterialRuntime material;
        RECT bounds{};
        std::vector<float> tops;
        std::vector<std::wstring> labels;
        std::vector<std::wstring> values;
        std::vector<float> valueWidths;
        UINT dpi = 96;
        float scale = 1.f, width = 0.f, height = 0.f, viewport = 0.f, content = 0.f;
        float scroll = 0.f, hoverY = 0.f, hoverFromY = 0.f, hoverTargetY = 0.f;
        float hoverAlpha = 0.f, hoverFromAlpha = 0.f, hoverTargetAlpha = 0.f;
        float progress = 0.f;
        MotionValue reveal{0.f};
        D2D1_POINT_2F pivot{};
        double start = 0., hoverStart = 0.;
        std::uint32_t contentGeneration = 0;
        int hot = -1, parentRow = -1, wheel = 0;
        bool opensLeft = false, materialAllowed = false, solidFallback = false;
    };
public:
    ContextMenu(HWND owner, POINT point, const Entries& entries, std::string_view language,
        const SettingsCanvas* host, bool applicationScope, bool translate, ContextMenuAppearance appearance)
        : owner_(owner), point_(point), entries_(entries), language_(language), host_(host),
          appearance_(appearance), applicationScope_(applicationScope), translate_(translate) {}

    std::optional<UINT> Run() {
        if (!IsWindow(owner_) || entries_.empty()) return {};
        // The same status menu renderer also serves the independent desktop
        // icon strip. Only popovers owned by the top bar use its motion.
        wchar_t ownerClass[64]{};
        topBar_ = DesktopStatus() && GetClassNameW(owner_, ownerClass, 64) &&
            !lstrcmpW(ownerClass, L"Lume.Native.MenuBar");
        animated_ = AnimationsEnabled();
        highContrast_ = HighContrast();
        // Tray commands remain available when settings started hidden or were minimized.
        ownerVisible_ = IsWindowVisible(owner_) && !IsIconic(owner_);
        WNDCLASSEXW cls{sizeof(cls)};
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = WindowProc;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = MenuClass;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return {};
        if (!OpenLevel(entries_, 0, -1)) {
            foreground_.Release();
            DestroyLevels(0);
            if (cancelled_) return 0u;
            return {};
        }
        const UINT_PTR subclassId = reinterpret_cast<UINT_PTR>(this);
        if (!SetWindowSubclass(owner_, OwnerProc, subclassId, reinterpret_cast<DWORD_PTR>(this))) {
            foreground_.Release();
            DestroyLevels(0);
            return {};
        }
        ContextMenu* previous = activeMenu;
        activeMenu = this;
        SetCapture(levels_.front()->hwnd);
        if (GetCapture() != levels_.front()->hwnd) Finish(0, true);
        UpdateTimer();
        MSG message{};
        bool quit = false;
        int quitCode = 0;
        while (!done_) {
            const BOOL fetched = GetMessageW(&message, nullptr, 0, 0);
            if (fetched <= 0) {
                quit = fetched == 0;
                quitCode = static_cast<int>(message.wParam);
                Finish(0, true);
                break;
            }
            if (!IsWindow(owner_) || (ownerVisible_ &&
                (!IsWindowVisible(owner_) || IsIconic(owner_)))) Finish(0, true);
            if (done_) break;
            if (message.message == WM_KEYDOWN) { Key(message.wParam); continue; }
            if (message.message == WM_SYSKEYDOWN) { Finish(0, true); continue; }
            if (message.message == WM_CHAR || message.message == WM_SYSCHAR ||
                message.message == WM_KEYUP) continue;
            if (message.message == WM_CANCELMODE ||
                (message.message == WM_ACTIVATEAPP && !message.wParam)) Finish(0, true);
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        activeMenu = previous;
        if (IsWindow(owner_)) RemoveWindowSubclass(owner_, OwnerProc, subclassId);
        if (!levels_.empty() && GetCapture() == levels_.front()->hwnd) ReleaseCapture();
        ticker_.Stop();
        foreground_.Release();
        DestroyLevels(0);
        if (quit) PostQuitMessage(quitCode);
        return IsWindow(owner_) ? result_ : 0;
    }

    void Cancel() {
        cancelled_ = true;
        Finish(0, true);
    }

    std::optional<IceMaterialStatus> InspectMaterial(HWND window) const {
        for (const auto& level : levels_)
            if (level->hwnd == window && UseMaterial(*level))
                return level->material.Status();
        return {};
    }

private:
    bool StartMenu() const { return appearance_ == ContextMenuAppearance::StartMenu; }
    bool DesktopStatus() const { return appearance_ == ContextMenuAppearance::DesktopStatus || StartMenu(); }
    float Edge() const { return DesktopStatus() ? 0.f : Shadow; }
    float MenuPadding() const { return Padding; }
    float ItemHeight() const { return DesktopStatus() ? 26.f : RowHeight; }
    float SeparatorSize() const { return DesktopStatus() ? 8.f : SeparatorHeight; }
    float LabelEnd() const { return StartMenu() ? 16.f : DesktopStatus() ? 12.f : LabelRight; }
    float LabelStart(const Entry&) const { return StartMenu() ? 16.f : DesktopStatus() ? 32.f : LabelLeft; }
    bool UseMaterial(const Level& level) const {
        return DesktopStatus() && level.materialAllowed && !level.solidFallback;
    }
    void ConfigureBackdrop(Level& level) {
        if (!DesktopStatus()) return;
        const bool transparency = platform::windows::WindowsTheme().transparency;
        KillTimer(level.hwnd, MaterialStartTimer);
        level.material.Detach();
        level.solidFallback = false;
        const LONG width = level.bounds.right-level.bounds.left;
        const LONG height = level.bounds.bottom-level.bounds.top;
        const LONG diameter = std::max(2L, static_cast<LONG>(std::lround(12.f * level.scale)));
        const auto region = CreateRoundRectRgn(0, 0, width+1, height+1, diameter, diameter);
        if (region && !SetWindowRgn(level.hwnd, region, FALSE)) DeleteObject(region);
        // The glass and native input window share the exact rounded footprint.
        // No transparent margin is exposed as an outer rectangular panel.
        const DWORD noCorners = 1, noBorder = 0xfffffffeu, noSystemBackdrop = 1;
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(level.hwnd, 33, &noCorners, sizeof(noCorners));
        DwmSetWindowAttribute(level.hwnd, 34, &noBorder, sizeof(noBorder));
        DwmSetWindowAttribute(level.hwnd, 38, &noSystemBackdrop, sizeof(noSystemBackdrop));
        DwmSetWindowAttribute(level.hwnd, 20, &dark, sizeof(dark));
        BOOL composition = FALSE;
        const bool allowed = !highContrast_ && transparency && !GetSystemMetrics(SM_REMOTESESSION) &&
            SUCCEEDED(DwmIsCompositionEnabled(&composition)) && composition;
        level.materialAllowed = allowed;
    }
    bool UpdateMaterial(Level& level, float opacity, float zoom) {
        using namespace platform::windows;
        IceMaterialParameters parameters{};
        parameters.size = sizeof(parameters);
        parameters.owner = level.hwnd;
        parameters.frosted = 1;
        parameters.opticalProfile = 1;
        parameters.studioScope = glass_scope::Dock;
        parameters.lightForeground = 1;
        parameters.cornerRadius = 6.f * zoom;
        if (zoom != 1.f) {
            // The D2D content and the input mask already use the transform.
            // The V7 presenter takes content relative to its moving lens, so
            // undo just that offset and keep the owner fixed for the gesture.
            parameters.lensOverride = 1;
            parameters.lensX = level.pivot.x * (1.f - zoom);
            parameters.lensY = level.pivot.y * (1.f - zoom);
            parameters.lensWidth = level.width * zoom;
            parameters.lensHeight = level.height * zoom;
            parameters.contentX = -parameters.lensX;
            parameters.contentY = -parameters.lensY;
        }
        parameters.opacityEnabled = 1;
        parameters.opacity = opacity;
        parameters.contentEnabled = 1;
        parameters.contentWidth = level.width;
        parameters.contentHeight = level.height;
        parameters.contentPixels = level.surface.Pixels();
        parameters.contentPixelWidth = level.surface.Width();
        parameters.contentPixelHeight = level.surface.Height();
        parameters.contentGeneration = level.contentGeneration;
        parameters.reducedMotion = !animated_;
        MaterialContact(level.hwnd, level.width, level.height, level.dpi,
            parameters.contactX, parameters.contactY);
        if (level.material.State() != WidgetMaterialState::Detached)
            return level.material.Update(parameters);
        if (!level.material.Attach(parameters)) return false;
        return SetTimer(level.hwnd, MaterialStartTimer, 1200, nullptr) != 0;
    }
    void MaterialFallback(Level& level) {
        if (!UseMaterial(level)) return;
        level.solidFallback = true;
        KillTimer(level.hwnd, MaterialStartTimer);
        level.material.Detach();
        Render(level);
    }
    void CheckMaterial(Level& level, bool expired = false) {
        if (!UseMaterial(level)) return;
        const auto status = level.material.Status();
        const bool ready = status.frameReady && status.frames;
        if (status.failed || (expired && !ready)) MaterialFallback(level);
        else if (ready) KillTimer(level.hwnd, MaterialStartTimer);
    }
    std::wstring Label(const Entry& entry) const {
        if (translate_ && entry.role == Role::Create &&
            (entry.label == L"新建待办" || entry.label == L"新建清单")) {
            if (entry.label == L"新建待办") return labels::Text{L"新建待办", L"新增待辦", L"New task"}.For(language_);
            return labels::Text{L"新建清单", L"新增清單", L"New list"}.For(language_);
        }
        return translate_ ? popover::Label(entry, language_) : entry.label;
    }
    float Measure(Level& level, const std::wstring& label, IDWriteTextFormat* format) {
        if (!writeFactory_) DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(writeFactory_.GetAddressOf()));
        if (!writeFactory_) return static_cast<float>(label.size()) * 14.f;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        if (FAILED(writeFactory_->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()),
            format ? format : level.canvas.body.Get(), 1800.f, ItemHeight(), &layout))) return 0.f;
        DWRITE_TEXT_METRICS metrics{};
        return SUCCEEDED(layout->GetMetrics(&metrics)) ? metrics.widthIncludingTrailingWhitespace : 0.f;
    }
    std::wstring Current(const Entry& entry) const {
        for (const auto& child : entry.children)
            if (child.checked && child.role != Role::Separator) return Label(child);
        return {};
    }
    bool OpenLevel(const Entries& entries, std::size_t depth, int parentRow) {
        if (entries.empty() || entries.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            return false;
        DestroyLevels(depth);
        auto value = std::make_unique<Level>();
        Level& level = *value;
        level.session = this;
        level.entries = &entries;
        level.depth = depth;
        level.parentRow = parentRow;
        if (!level.canvas.InitializePopup(language_, host_)) return false;
        POINT anchor = point_;
        if (depth) {
            const auto& parent = *levels_[depth - 1];
            anchor.x = parent.bounds.right - static_cast<LONG>(std::lround(Edge() * parent.scale));
            anchor.y = parent.bounds.top + static_cast<LONG>(std::lround(
                (Edge() + MenuPadding() + parent.tops[static_cast<std::size_t>(parentRow)] - parent.scroll) * parent.scale));
        }
        const HMONITOR monitorHandle = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(monitorHandle, &monitor)) return false;
        level.dpi = MonitorDpi(monitorHandle, owner_);
        level.scale = static_cast<float>(level.dpi) / 96.f;
        float width = StartMenu() ? 148.f : DesktopStatus() ? 196.f : 224.f;
        for (const auto& entry : entries) {
            level.tops.push_back(level.content);
            level.labels.push_back(Label(entry));
            level.values.push_back(Current(entry));
            const auto& current = level.values.back();
            const float valueWidth = current.empty() ? 0.f :
                std::min(MaxValueWidth, std::ceil(Measure(level, current, level.canvas.detail.Get())));
            level.valueWidths.push_back(valueWidth);
            if (entry.role == Role::Separator) { level.content += SeparatorSize(); continue; }
            float wanted = LabelStart(entry) + LabelEnd() +
                std::ceil(Measure(level, level.labels.back(), level.canvas.body.Get())) + 2.f;
            if (!entry.children.empty()) wanted += ArrowWidth;
            if (!current.empty()) wanted += valueWidth + ValueGap;
            width = std::max(width, wanted);
            level.content += ItemHeight();
        }
        const RECT work = monitor.rcWork;
        const int margin = std::max(1, static_cast<int>(std::ceil(4.f * level.scale)));
        const int availableWidth = std::max(1L, work.right - work.left - margin * 2);
        const int availableHeight = std::max(1L, work.bottom - work.top - margin * 2);
        const int pixelsWide = std::min(availableWidth,
            static_cast<int>(std::ceil(std::min(width, 470.f) * level.scale)));
        const int pixelsHigh = std::min(availableHeight,
            static_cast<int>(std::ceil((level.content + (Edge() + MenuPadding()) * 2.f) * level.scale)));
        level.width = static_cast<float>(pixelsWide) / level.scale;
        level.height = static_cast<float>(pixelsHigh) / level.scale;
        level.viewport = std::max(1.f, level.height - (Edge() + MenuPadding()) * 2.f);
        int x = anchor.x - static_cast<int>(std::lround(Edge() * level.scale));
        int y = anchor.y - static_cast<int>(std::lround((Edge() + MenuPadding()) * level.scale));
        if (depth) {
            const auto& parent = *levels_[depth - 1];
            if (x + pixelsWide > work.right - margin) {
                x = parent.bounds.left + static_cast<int>(std::lround(Edge() * parent.scale)) -
                    pixelsWide + static_cast<int>(std::lround(Edge() * level.scale));
                level.opensLeft = true;
            }
        }
        x = std::clamp(x, static_cast<int>(work.left) + margin,
            static_cast<int>(work.right) - margin - pixelsWide);
        y = std::clamp(y, static_cast<int>(work.top) + margin,
            static_cast<int>(work.bottom) - margin - pixelsHigh);
        level.bounds = {x, y, x + pixelsWide, y + pixelsHigh};
        if (topBar_) {
            // Keep the pivot under the trigger even when clamping the clock
            // menu against the right edge or a submenu against the bottom.
            if (depth) {
                level.pivot = {level.opensLeft ? level.width : 0.f,
                    std::clamp((anchor.y - y) / level.scale + ItemHeight() * .5f, 0.f, level.height)};
            } else {
                POINT cursor{};
                RECT bar{};
                const bool pointed = GetCursorPos(&cursor) && GetWindowRect(owner_, &bar) &&
                    PtInRect(&bar, cursor) && cursor.x >= anchor.x;
                level.pivot = {std::clamp(pointed ? (cursor.x - x) / level.scale :
                    (anchor.x - x) / level.scale + 16.f, 0.f, level.width), 0.f};
            }
        }
        level.start = Now();
        level.progress = animated_ ? 0.f : 1.f;
        levels_.push_back(std::move(value));
        // Desktop surfaces such as Dock do not activate themselves. Take keyboard
        // focus for the root when needed, keeping an active edit control focused.
        const bool activate = !depth && (!GetFocus() ||
            GetWindowThreadProcessId(GetForegroundWindow(), nullptr) != GetCurrentThreadId());
        level.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | (activate ? 0 : WS_EX_NOACTIVATE),
            MenuClass, L"", WS_POPUP, x, y, pixelsWide, pixelsHigh,
            owner_, nullptr, GetModuleHandleW(nullptr), &level);
        if (!level.hwnd) { levels_.pop_back(); return false; }
        if (!window_layer::Register(level.hwnd, applicationScope_ ? window_layer::Kind::ExplicitTool :
            window_layer::Kind::Popup, owner_)) {
            DestroyLevels(depth);
            return false;
        }
        ConfigureBackdrop(level);
        Render(level);
        if (done_) return false;
        if (topBar_) {
            if (animated_) level.reveal.Retarget(1.f, MotionValue::Clock::now(),
                MotionValue::Duration(menu_motion::OpenMs));
            else level.reveal.Snap(1.f);
        }
        if (activate) foreground_.RecordForeground(level.hwnd);
        ShowWindow(level.hwnd, activate ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
        if (!IsWindowVisible(level.hwnd) || done_) { if (activate) foreground_.Release(); Cancel(); return false; }
        if (activate) foreground_.Activate();
        SetWindowPos(level.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        UpdateTimer();
        return true;
    }
    void DestroyLevels(std::size_t first) {
        ticker_.Pause();
        while (levels_.size() > first) {
            auto& level = *levels_.back();
            level.material.Detach();
            if (IsWindow(level.hwnd)) {
                SetWindowLongPtrW(level.hwnd, GWLP_USERDATA, 0);
                KillTimer(level.hwnd, MaterialStartTimer);
                DestroyWindow(level.hwnd);
            }
            levels_.pop_back();
        }
        if (pendingDepth_ >= first) pending_ = false;
    }
    bool Selectable(const Level& level, int row) const {
        return row >= 0 && row < static_cast<int>(level.entries->size()) &&
            (*level.entries)[static_cast<std::size_t>(row)].enabled &&
            (*level.entries)[static_cast<std::size_t>(row)].role != Role::Separator;
    }
    int Next(const Level& level, int current, int direction) const {
        const int count = static_cast<int>(level.entries->size());
        for (int step = 0; step < count; ++step) {
            current = (current + direction + count) % count;
            if (Selectable(level, current)) return current;
        }
        return -1;
    }
    void ScrollTo(Level& level, int row) {
        if (row < 0) return;
        const float top = level.tops[static_cast<std::size_t>(row)];
        if (top < level.scroll) level.scroll = top;
        if (top + ItemHeight() > level.scroll + level.viewport)
            level.scroll = top + ItemHeight() - level.viewport;
        level.scroll = std::clamp(level.scroll, 0.f, std::max(0.f, level.content - level.viewport));
    }
    std::pair<int, int> Hit(POINT point) const {
        for (std::size_t count = levels_.size(); count > 0; --count) {
            const auto& level = *levels_[count - 1];
            float x = static_cast<float>(point.x - level.bounds.left) / level.scale;
            float y = static_cast<float>(point.y - level.bounds.top) / level.scale;
            if (topBar_) {
                const float zoom = menu_motion::Sample(level.progress).scale;
                x = level.pivot.x + (x - level.pivot.x) / zoom;
                y = level.pivot.y + (y - level.pivot.y) / zoom;
            }
            if (x < Edge() || x >= level.width - Edge() || y < Edge() ||
                y >= level.height - Edge()) continue;
            const float offset = y - Edge() - MenuPadding() + level.scroll;
            if (y < Edge() + MenuPadding() || y >= level.height - Edge() - MenuPadding())
                return {static_cast<int>(count - 1), -1};
            for (std::size_t index = 0; index < level.tops.size(); ++index) {
                const float bottom = level.tops[index] +
                    ((*level.entries)[index].role == Role::Separator ? SeparatorSize() : ItemHeight());
                if (offset >= level.tops[index] && offset < bottom)
                    return {static_cast<int>(count - 1), static_cast<int>(index)};
            }
            return {static_cast<int>(count - 1), -1};
        }
        return {-1, -1};
    }
    void Hover(Level& level, int row) {
        if (!Selectable(level, row)) row = -1;
        if (level.hot == row) return;
        TickValues(level);
        level.hot = row;
        level.hoverFromY = level.hoverY;
        level.hoverTargetY = row < 0 ? level.hoverY : level.tops[static_cast<std::size_t>(row)];
        if (level.hoverAlpha < .001f) level.hoverFromY = level.hoverTargetY;
        level.hoverFromAlpha = level.hoverAlpha;
        level.hoverTargetAlpha = row < 0 ? 0.f : 1.f;
        level.hoverStart = Now();
        if (!animated_) {
            level.hoverY = level.hoverTargetY;
            level.hoverAlpha = level.hoverTargetAlpha;
        }
        Render(level);
    }
    void Move(POINT point) {
        if (closing_) return;
        const auto hit = Hit(point);
        if (hit.first < 0) {
            pending_ = false;
            if (!levels_.empty()) Hover(*levels_.back(), -1);
            UpdateTimer();
            return;
        }
        const auto depth = static_cast<std::size_t>(hit.first);
        auto& level = *levels_[depth];
        Hover(level, hit.second);
        const bool hasChild = Selectable(level, hit.second) &&
            !(*level.entries)[static_cast<std::size_t>(hit.second)].children.empty();
        if (levels_.size() > depth + 1 &&
            levels_[depth + 1]->parentRow == hit.second) {
            pending_ = false;
        } else if (hasChild || levels_.size() > depth + 1) {
            if (!pending_ || pendingDepth_ != depth || pendingRow_ != hit.second) {
                pendingDepth_ = depth;
                pendingRow_ = hit.second;
                pendingStart_ = Now();
                pending_ = true;
            }
        } else pending_ = false;
        UpdateTimer();
    }
    void OpenChild(std::size_t depth, int row, bool keyboard) {
        if (depth >= levels_.size()) return;
        auto& level = *levels_[depth];
        if (!Selectable(level, row)) return;
        const auto& children = (*level.entries)[static_cast<std::size_t>(row)].children;
        if (children.empty()) return;
        if (levels_.size() <= depth + 1 || levels_[depth + 1]->parentRow != row)
            if (!OpenLevel(children, depth + 1, row)) return;
        if (keyboard) {
            auto& child = *levels_[depth + 1];
            const int first = Next(child, -1, 1);
            ScrollTo(child, first);
            Hover(child, first);
        }
        pending_ = false;
        UpdateTimer();
    }
    void Invoke(std::size_t depth, int row) {
        if (closing_ || depth >= levels_.size() || !Selectable(*levels_[depth], row)) return;
        const auto& entry = (*levels_[depth]->entries)[static_cast<std::size_t>(row)];
        if (!entry.children.empty()) OpenChild(depth, row, true);
        else if (entry.command) Finish(entry.command);
    }
    void Key(WPARAM key) {
        if (closing_ || levels_.empty()) return;
        const auto depth = levels_.size() - 1;
        auto& level = *levels_[depth];
        int next = level.hot;
        switch (key) {
        case VK_UP: next = Next(level, next < 0 ? 0 : next, -1); break;
        case VK_DOWN: next = Next(level, next, 1); break;
        case VK_HOME: next = Next(level, -1, 1); break;
        case VK_END: next = Next(level, 0, -1); break;
        case VK_PRIOR: case VK_NEXT: {
            const int direction = key == VK_PRIOR ? -1 : 1;
            for (int step = 0; step < std::max(1, static_cast<int>(level.viewport / ItemHeight())); ++step)
                next = Next(level, next, direction);
            break;
        }
        case VK_RIGHT: OpenChild(depth, next, true); return;
        case VK_LEFT:
            if (depth) { DestroyLevels(depth); UpdateTimer(); }
            return;
        case VK_RETURN: case VK_SPACE:
            if (next < 0) next = Next(level, -1, 1);
            Invoke(depth, next);
            return;
        case VK_ESCAPE:
            if (depth) { DestroyLevels(depth); UpdateTimer(); }
            else Finish(0);
            return;
        case VK_TAB: Finish(0, true); return;
        default: return;
        }
        pending_ = false;
        ScrollTo(level, next);
        Hover(level, next);
        UpdateTimer();
    }
    void Finish(UINT result, bool immediate = false) {
        if (done_) return;
        if (closing_) {
            if (immediate) done_ = true;
            return;
        }
        result_ = result;
        if (immediate || !animated_ || levels_.empty()) { done_ = true; return; }
        if (!closing_) {
            for (auto& level : levels_) {
                TickValues(*level);
                if (topBar_) level->reveal.Retarget(0.f, MotionValue::Clock::now(),
                    MotionValue::Duration(menu_motion::CloseMs));
            }
            closing_ = true;
            closeStart_ = Now();
            pending_ = false;
        }
        UpdateTimer();
    }
    void TickValues(Level& level) {
        const double now = Now();
        if (topBar_) {
            if (!animated_) level.reveal.Snap(closing_ ? 0.f : 1.f);
            level.progress = level.reveal.Value(MotionValue::Clock::now());
        } else if (!closing_) level.progress = animated_ ?
            Ease(static_cast<float>((now - level.start) / OpenDuration)) : 1.f;
        const float amount = animated_ ?
            Ease(static_cast<float>((now - level.hoverStart) / HoverDuration)) : 1.f;
        level.hoverY = level.hoverFromY + (level.hoverTargetY - level.hoverFromY) * amount;
        level.hoverAlpha = level.hoverFromAlpha +
            (level.hoverTargetAlpha - level.hoverFromAlpha) * amount;
    }
    void Tick() {
        if (done_) return;
        if (pending_ && Now() - pendingStart_ >= 215.) {
            const auto depth = pendingDepth_;
            const int row = pendingRow_;
            pending_ = false;
            if (depth < levels_.size()) {
                if (Selectable(*levels_[depth], row) &&
                    !(*levels_[depth]->entries)[static_cast<std::size_t>(row)].children.empty())
                    OpenChild(depth, row, false);
                else DestroyLevels(depth + 1);
            }
        }
        if (closing_ && (!animated_ || Now() - closeStart_ >= (topBar_ ? menu_motion::CloseMs : CloseDuration))) {
            done_ = true;
            return;
        }
        for (auto& level : levels_) { TickValues(*level); Render(*level); }
        UpdateTimer();
    }
    void UpdateTimer() {
        if (levels_.empty() || !levels_.front()->hwnd) return;
        bool moving = closing_ || pending_;
        for (const auto& level : levels_) moving = moving || level->progress < 1.f ||
            std::abs(level->hoverY - level->hoverTargetY) > .01f ||
            std::abs(level->hoverAlpha - level->hoverTargetAlpha) > .001f;
        const bool want = !done_ && moving;
        if (ticker_.Running() == want) return;
        if (want) {
            ticker_.Run(levels_.front()->hwnd, [this] {
                Tick();
                if (done_) ticker_.Pause();
            });
        } else {
            ticker_.Pause();
        }
    }
    void DrawIcon(Level& level, const Entry& entry, float x, float y, D2D1_COLOR_F ink) {
        auto& canvas = level.canvas;
        if (entry.color) {
            canvas.FillEllipse(x, y, 6.f, 6.f, D2D1::ColorF(*entry.color));
            canvas.SetBrush(ink);
            canvas.target->DrawEllipse({{x, y}, 6.f, 6.f}, canvas.brush.Get(), .7f);
            return;
        }
        canvas.SetBrush(ink);
        const auto line = [&](float ax, float ay, float bx, float by) {
            canvas.target->DrawLine({x + ax, y + ay}, {x + bx, y + by}, canvas.brush.Get(), 1.35f);
        };
        switch (entry.role) {
        case Role::Lock: case Role::Create: case Role::Settings: case Role::Close:
            popover::Icon(canvas, entry.role, x, y, ink); break;
        case Role::Delete: popover::Icon(canvas, Role::Close, x, y, ink); break;
        case Role::Material:
            canvas.DrawRoundRect(x - 6.f, y - 7.f, x + 4.f, y + 4.f, 2.f, ink, 1.3f);
            line(-3.f, 7.f, 7.f, 7.f); line(7.f, 7.f, 7.f, -3.f); break;
        case Role::Style:
            for (float dx : {-6.f, 2.f}) for (float dy : {-6.f, 2.f})
                canvas.DrawRoundRect(x + dx, y + dy, x + dx + 4.f, y + dy + 4.f, 1.f, ink, 1.2f);
            break;
        case Role::Size:
            canvas.DrawRoundRect(x - 6.f, y - 6.f, x + 6.f, y + 6.f, 1.f, ink, 1.2f);
            line(-3.f, 3.f, 3.f, -3.f); line(0.f, -3.f, 3.f, -3.f); line(3.f, -3.f, 3.f, 0.f);
            break;
        case Role::Position:
            line(-7.f, 0.f, 7.f, 0.f); line(0.f, -7.f, 0.f, 7.f);
            line(-7.f, 0.f, -4.f, -3.f); line(-7.f, 0.f, -4.f, 3.f);
            line(7.f, 0.f, 4.f, -3.f); line(7.f, 0.f, 4.f, 3.f);
            line(0.f, -7.f, -3.f, -4.f); line(0.f, -7.f, 3.f, -4.f);
            line(0.f, 7.f, -3.f, 4.f); line(0.f, 7.f, 3.f, 4.f); break;
        case Role::Location:
            canvas.target->DrawEllipse({{x, y - 2.f}, 5.f, 5.f}, canvas.brush.Get(), 1.3f);
            canvas.FillEllipse(x, y - 2.f, 1.5f, 1.5f, ink);
            line(-4.f, 1.f, 0.f, 8.f); line(0.f, 8.f, 4.f, 1.f); break;
        case Role::Display:
            canvas.DrawRoundRect(x - 7.f, y - 6.f, x + 7.f, y + 3.f, 1.5f, ink, 1.3f);
            line(0.f, 3.f, 0.f, 7.f); line(-4.f, 7.f, 4.f, 7.f); break;
        case Role::Edit:
            line(-6.f, 5.f, 4.f, -5.f); line(-3.f, 7.f, 7.f, -3.f);
            line(4.f, -5.f, 7.f, -3.f); line(-6.f, 5.f, -7.f, 8.f);
            line(-7.f, 8.f, -3.f, 7.f); break;
        case Role::Refresh:
            canvas.target->DrawEllipse({{x, y}, 5.5f, 5.5f}, canvas.brush.Get(), 1.3f);
            line(4.f, -5.f, 7.f, -4.f); line(7.f, -4.f, 6.f, -8.f); break;
        default: break;
        }
    }
    void Render(Level& level) {
        if (done_ || !level.hwnd) return;
        const UINT widthPixels = static_cast<UINT>(level.bounds.right - level.bounds.left);
        const UINT heightPixels = static_cast<UINT>(level.bounds.bottom - level.bounds.top);
        if (!level.surface.EnsureSize(widthPixels, heightPixels) ||
            FAILED(level.canvas.EnsureRenderTarget(level.hwnd, level.dpi, level.surface.Dc()))) {
            Finish(0, true);
            return;
        }
        auto& canvas = level.canvas;
        auto* target = canvas.target.Get();
        auto background = highContrast_ ? SystemColor(COLOR_MENU) :
            D2D1::ColorF(DesktopStatus() ? (UseMaterial(level) ? 0x000000 : 0x34404c) : 0xFCFCFD);
        if (UseMaterial(level)) background.a = .004f;
        const auto foreground = highContrast_ ? SystemColor(COLOR_MENUTEXT) :
            D2D1::ColorF(DesktopStatus() ? 0xFFFFFF : 0x242428);
        const auto selected = highContrast_ ? SystemColor(COLOR_HIGHLIGHT) : D2D1::ColorF(0x3478F6);
        const auto selectedText = highContrast_ ? SystemColor(COLOR_HIGHLIGHTTEXT) : D2D1::ColorF(0xFFFFFF);
        const auto disabled = highContrast_ ? SystemColor(COLOR_GRAYTEXT) :
            D2D1::ColorF(DesktopStatus() ? 0xb9c0c7 : 0xA0A0A5);
        canvas.BeginFrame(MotionValue::Clock::now(), animated_, 1);
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        target->Clear(D2D1::ColorF(0x000000, 0.f));
        const auto frame = menu_motion::Sample(level.progress);
        const float zoom = topBar_ ? frame.scale : DesktopStatus() ? 1.f : .98f + .02f * level.progress;
        const D2D1_POINT_2F pivot = topBar_ ? level.pivot : D2D1::Point2F(
            level.opensLeft ? level.width - Edge() : Edge(), Edge() + MenuPadding());
        target->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom, pivot));
        if (!highContrast_ && !DesktopStatus()) {
            for (float inset = 0.f; inset < Edge(); inset += 1.f)
                canvas.FillRoundRect(inset, inset + 2.f, level.width - inset,
                    level.height - inset, 14.f, D2D1::ColorF(0x000000, .009f));
        }
        canvas.FillRoundRect(Edge(), Edge(), level.width - Edge(), level.height - Edge(),
            DesktopStatus() ? 6.f : 8.f, background);
        if (!UseMaterial(level))
            canvas.DrawRoundRect(Edge() + .5f, Edge() + .5f, level.width - Edge() - .5f,
                level.height - Edge() - .5f, DesktopStatus() ? 5.5f : 7.5f,
                highContrast_ ? foreground : D2D1::ColorF(DesktopStatus() ? 0xFFFFFF : 0x000000, DesktopStatus() ? .18f : .14f));
        const float top = Edge() + MenuPadding();
        target->PushAxisAlignedClip(D2D1::RectF(Edge() + 1.f, top,
            level.width - Edge() - 1.f, top + level.viewport), D2D1_ANTIALIAS_MODE_ALIASED);
        if (level.hoverAlpha > .001f) {
            auto highlight = selected;
            highlight.a *= level.hoverAlpha;
            const float y = top + level.hoverY - level.scroll;
            canvas.FillRoundRect(Edge() + 4.f, y + 1.f, level.width - Edge() - 4.f,
                y + ItemHeight() - 1.f, 5.f, highlight);
        }
        for (std::size_t index = 0; index < level.entries->size(); ++index) {
            const auto& entry = (*level.entries)[index];
            const float y = top + level.tops[index] - level.scroll;
            const float rowHeight = entry.role == Role::Separator ? SeparatorSize() : ItemHeight();
            if (y + rowHeight < top || y > top + level.viewport) continue;
            if (entry.role == Role::Separator) {
                const float inset = DesktopStatus() ? 10.f : 12.f;
                canvas.FillRect(Edge() + inset, y + SeparatorSize() / 2.f - .5f, level.width - Edge() - inset,
                    y + SeparatorSize() / 2.f + .5f, highContrast_ ? disabled :
                        D2D1::ColorF(DesktopStatus() ? 0xFFFFFF : 0x000000, DesktopStatus() ? .18f : .12f));
                continue;
            }
            const float coverage = std::clamp(1.f - std::abs(level.tops[index] - level.hoverY) /
                ItemHeight(), 0.f, 1.f) * level.hoverAlpha;
            const auto ink = entry.enabled ? Mix(foreground, selectedText, coverage) : disabled;
            const float center = y + ItemHeight() / 2.f;
            if (entry.checked) {
                canvas.SetBrush(ink);
                target->DrawLine({Edge() + 10.f, center}, {Edge() + 13.f, center + 3.f},
                    canvas.brush.Get(), 1.6f);
                target->DrawLine({Edge() + 13.f, center + 3.f}, {Edge() + 19.f, center - 4.f},
                    canvas.brush.Get(), 1.6f);
            }
            if (!StartMenu() && (!DesktopStatus() || !entry.checked))
                DrawIcon(level, entry, Edge() + (DesktopStatus() ? 16.f : 34.f), center, ink);
            float right = level.width - LabelEnd();
            const auto& current = level.values[index];
            if (!entry.children.empty()) {
                canvas.SetBrush(ink);
                target->DrawLine({right - 3.f, center - 3.f}, {right, center}, canvas.brush.Get(), 1.4f);
                target->DrawLine({right, center}, {right - 3.f, center + 3.f}, canvas.brush.Get(), 1.4f);
                right -= ArrowWidth;
            }
            if (!current.empty()) {
                const float valueWidth = level.valueWidths[index];
                canvas.Text(current.c_str(), canvas.detail.Get(), right - valueWidth, y, right,
                    y + ItemHeight(), entry.enabled ? Mix(highContrast_ ? foreground :
                        D2D1::ColorF(DesktopStatus() ? 0xb9c0c7 : 0x7B7B82), selectedText, coverage) : disabled);
                right -= valueWidth + ValueGap;
            }
            canvas.Text(level.labels[index].c_str(), canvas.body.Get(), LabelStart(entry), y,
                right, y + ItemHeight(), ink);
        }
        target->PopAxisAlignedClip();
        if (level.content > level.viewport) {
            const float track = std::max(1.f, level.viewport - 4.f);
            const float thumb = std::max(18.f, track * level.viewport / level.content);
            const float position = level.scroll / (level.content - level.viewport);
            canvas.FillRoundRect(level.width - Edge() - 4.f,
                top + 2.f + (track - thumb) * position, level.width - Edge() - 2.f,
                top + 2.f + (track - thumb) * position + thumb, 1.f,
                highContrast_ ? foreground : D2D1::ColorF(DesktopStatus() ? 0xFFFFFF : 0x000000, .28f));
        }
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        const HRESULT result = target->EndDraw();
        canvas.EndFrame();
        const float close = closing_ && !topBar_ ? 1.f - Ease(static_cast<float>((Now() - closeStart_) / CloseDuration)) : 1.f;
        if (FAILED(result)) { Finish(0, true); return; }
        const float opacity = topBar_ ? frame.opacity : std::clamp(level.progress * close, 0.f, 1.f);
        if (UseMaterial(level)) {
            // As in the control center, one material lease presents the glass
            // and V7 content together. This HWND keeps only an input surface.
            if (!level.inputSurface.EnsureSize(widthPixels, heightPixels)) {
                MaterialFallback(level);
                return;
            }
            const auto count = static_cast<std::size_t>(widthPixels) * heightPixels;
            const auto* source = level.surface.Pixels();
            auto* input = level.inputSurface.Pixels();
            for (std::size_t index = 0; index < count; ++index)
                input[index] = (source[index] >> 24) ? 0x01000000u : 0;
            if (!level.inputSurface.PresentFrame(level.hwnd)) { Finish(0, true); return; }
            if (++level.contentGeneration == 0) ++level.contentGeneration;
            if (!UpdateMaterial(level, opacity, zoom)) MaterialFallback(level);
            return;
        }
        if (!level.surface.PresentFrame(level.hwnd, nullptr,
            static_cast<BYTE>(std::lround(255.f * opacity)))) Finish(0, true);
    }
    static LRESULT CALLBACK OwnerProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR reference) {
        auto* self = reinterpret_cast<ContextMenu*>(reference);
        if (message == WM_NCDESTROY || message == WM_CANCELMODE ||
            (message == WM_ACTIVATEAPP && !wp) || (message == WM_ENABLE && !wp) ||
            (message == WM_SHOWWINDOW && !wp && self->ownerVisible_) ||
            message == WM_MOVE || message == WM_SIZE || message == WM_DPICHANGED ||
            message == WM_DISPLAYCHANGE) self->Cancel();
        if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, OwnerProc, id);
        return DefSubclassProc(hwnd, message, wp, lp);
    }
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
        auto* level = reinterpret_cast<Level*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            level = static_cast<Level*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            level->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(level));
        }
        if (!level) return DefWindowProcW(hwnd, message, wp, lp);
        auto& self = *level->session;
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            self.Render(*level);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (wp && level->surface.Dc())
                BitBlt(reinterpret_cast<HDC>(wp), 0, 0, static_cast<int>(level->surface.Width()),
                    static_cast<int>(level->surface.Height()), level->surface.Dc(), 0, 0, SRCCOPY);
            return 0;
        case WM_TIMER:
            if (wp == MaterialStartTimer) {
                KillTimer(hwnd, MaterialStartTimer);
                self.CheckMaterial(*level, true);
                return 0;
            }
            break;
        case IceMaterialStatusChangedMessage:
            self.CheckMaterial(*level);
            return 0;
        case WM_SETTINGCHANGE:
            self.animated_ = AnimationsEnabled();
            self.highContrast_ = HighContrast();
            for (auto& menuLevel : self.levels_) self.ConfigureBackdrop(*menuLevel);
            self.Tick();
            return 0;
        case WM_MOUSEMOVE: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            self.Move(point);
            return 0;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            const auto hit = self.Hit(point);
            self.pressedDepth_ = hit.first;
            self.pressedRow_ = hit.second;
            if (message != WM_LBUTTONDOWN || hit.first < 0) self.Finish(0);
            else self.Move(point);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            const auto hit = self.Hit(point);
            if (hit.first >= 0 && hit.first == self.pressedDepth_ && hit.second == self.pressedRow_)
                self.Invoke(static_cast<std::size_t>(hit.first), hit.second);
            self.pressedDepth_ = self.pressedRow_ = -1;
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (self.closing_) return 0;
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const auto hit = self.Hit(point);
            if (hit.first < 0) return 0;
            auto& scrolling = *self.levels_[static_cast<std::size_t>(hit.first)];
            self.DestroyLevels(scrolling.depth + 1);
            scrolling.wheel += GET_WHEEL_DELTA_WPARAM(wp);
            const int steps = scrolling.wheel / WHEEL_DELTA;
            scrolling.wheel %= WHEEL_DELTA;
            scrolling.scroll = std::clamp(scrolling.scroll - steps * self.ItemHeight() * 3.f, 0.f,
                std::max(0.f, scrolling.content - scrolling.viewport));
            self.Move(point);
            self.Render(scrolling);
            return 0;
        }
        case WM_KEYDOWN: self.Key(wp); return 0;
        case WM_CAPTURECHANGED:
            if (self.levels_.empty() || reinterpret_cast<HWND>(lp) != self.levels_.front()->hwnd)
                self.Cancel();
            return 0;
        case WM_CANCELMODE: case WM_CLOSE: case WM_DISPLAYCHANGE: case WM_DPICHANGED:
            self.Cancel(); return 0;
        case WM_ACTIVATEAPP:
            if (!wp) self.Cancel();
            return 0;
        case WM_DESTROY:
            self.ticker_.Stop();
            KillTimer(hwnd, MaterialStartTimer);
            level->material.Detach();
            self.Cancel();
            return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, message, wp, lp);
    }

    HWND owner_ = nullptr;
    POINT point_{};
    const Entries& entries_;
    const std::string language_;
    const SettingsCanvas* host_ = nullptr;
    ContextMenuAppearance appearance_ = ContextMenuAppearance::Settings;
    Microsoft::WRL::ComPtr<IDWriteFactory> writeFactory_;
    platform::windows::VBlankTicker ticker_;
    std::vector<std::unique_ptr<Level>> levels_;
    std::size_t pendingDepth_ = 0;
    double pendingStart_ = 0., closeStart_ = 0.;
    int pendingRow_ = -1, pressedDepth_ = -1, pressedRow_ = -1;
    UINT result_ = 0;
    bool applicationScope_ = false, translate_ = true, animated_ = true;
    bool cancelled_ = false, topBar_ = false;
    bool highContrast_ = false, ownerVisible_ = false, closing_ = false, done_ = false, pending_ = false;
    platform::windows::ForegroundLease foreground_;
};
}

std::optional<UINT> TrackContextMenu(HWND owner, POINT position, const Entries& entries,
    std::string_view language, const SettingsCanvas* host, bool applicationScope,
    bool translateWidgetRoles, ContextMenuAppearance appearance) {
    if (activeMenu) activeMenu->Cancel();
    ContextMenu menu(owner, position, entries, language, host, applicationScope, translateWidgetRoles, appearance);
    return menu.Run();
}

void CancelContextMenus() {
    if (activeMenu) activeMenu->Cancel();
}
std::optional<IceMaterialStatus> InspectContextMenuMaterial(HWND window) {
    return activeMenu ? activeMenu->InspectMaterial(window) : std::optional<IceMaterialStatus>{};
}
}
