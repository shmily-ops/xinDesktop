#include "apps/settings-shell/widgets/organizer_quick_editor.h"
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "apps/settings-shell/ui/settings_page.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace lume::remake {
namespace {
using Clock = MotionValue::Clock;
using Command = ui::PageCommand;
using Widget = DesktopWidgetComponent;
constexpr wchar_t WindowClass[] = L"Lume.OrganizerIconEditor";
constexpr float Width = 462.f, Side = PopoverGlass::Margin + 10.f, ContentTop = 52.f;
constexpr float Footer = PopoverGlass::Margin + 14.f;
constexpr labels::Text Icons{L"图标", L"圖示", L"Icons"};

bool AnimationsEnabled() {
    BOOL client = TRUE, menu = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &client, 0);
    SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &menu, 0);
    return client && menu;
}

std::wstring Percent(int value) { return std::to_wstring(value) + L"%"; }
std::wstring Dips(int value) { return std::to_wstring(value) + L" DIP"; }

class IconPage final : public SettingsPage {
public:
    explicit IconPage(DesktopWidgetController& widgets) : widgets_(widgets) {
        selected_ = widgets_.State(Widget::Organizer).value("selectedCollectionId", "");
    }
    labels::Text Error() const override {
        return failed_ ? labels::SettingsSaveFailed : SettingsPage::Error();
    }

private:
    bool Apply(Command command) {
        if (selected_.empty() ||
            widgets_.State(Widget::Organizer).value("selectedCollectionId", "") != selected_) return false;
        const bool saved = widgets_.Apply(Widget::Organizer, command);
        failed_ = !saved;
        RebuildAfterCommit();
        return saved;
    }

    void Build() override {
        const auto state = widgets_.State(Widget::Organizer);
        rows_.Group(Icons, [this] { return Apply(Command::OrganizerResetIconAppearance); });
        rows_.Slider({L"图标大小", L"圖示大小", L"Icon size"}, labels::Empty, labels::Empty,
            50, 120, 1, state.value("iconScale", 100), [this](int value) {
                return Apply(static_cast<Command>(static_cast<int>(Command::OrganizerIconScaleFirst) + value - 50));
            }, Percent);
        rows_.Slider({L"图标间距", L"圖示間距", L"Icon spacing"}, labels::Empty, labels::Empty,
            0, 24, 1, state.value("iconSpacing", 8), [this](int value) {
                return Apply(static_cast<Command>(static_cast<int>(Command::OrganizerIconSpacingFirst) + value));
            }, Dips);
        rows_.Switch({L"显示图标名称", L"顯示圖示名稱", L"Show icon names"},
            state.value("showNames", true), [this](int on) {
                return Apply(on ? Command::OrganizerShowNamesOn : Command::OrganizerShowNamesOff);
            });
    }

    DesktopWidgetController& widgets_;
    std::string selected_;
    bool failed_ = false;
};

class IconEditor final {
public:
    IconEditor(HWND owner, POINT anchor, DesktopWidgetController& widgets,
        std::string_view language, const SettingsCanvas* host)
        : owner_(owner), anchor_(anchor), language_(language), host_(host), page_(widgets) {
        page_.Refresh(language_);
    }

    void Run() {
        if (!IsWindow(owner_) || active_ || !canvas_.InitializePopup(language_, host_)) return;
        dpi_ = GetDpiForWindow(owner_);
        if (!dpi_) dpi_ = 96;
        scale_ = dpi_ / 96.f;
        if (!Place()) return;
        WNDCLASSEXW windowClass{sizeof(windowClass)};
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpfnWndProc = Procedure;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.lpszClassName = WindowClass;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, WindowClass, L"", WS_POPUP,
            bounds_.left, bounds_.top, bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
            owner_, nullptr, windowClass.hInstance, this);
        if (!hwnd_) return;
        active_ = hwnd_;
        const UINT actualDpi = GetDpiForWindow(hwnd_);
        if (actualDpi && actualDpi != dpi_) {
            dpi_ = actualDpi;
            scale_ = dpi_ / 96.f;
            if (!Place()) { DestroyWindow(hwnd_); active_ = nullptr; return; }
            SetWindowPos(hwnd_, nullptr, bounds_.left, bounds_.top,
                bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, SWP_NOACTIVATE | SWP_NOZORDER);
        }
        if (!Prepare() || !platform::windows::window_layer::Register(hwnd_,
                platform::windows::window_layer::Kind::Popup, owner_)) {
            DestroyWindow(hwnd_);
            active_ = nullptr;
            return;
        }
        animated_ = AnimationsEnabled();
        open_.Snap(animated_ ? 0.f : 1.f);
        open_.Retarget(1.f, Clock::now(), MotionValue::Duration(185));
        if (!Render()) { DestroyWindow(hwnd_); active_ = nullptr; return; }
        foreground_.RecordForeground(hwnd_);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        foreground_.Activate();
        SetCapture(hwnd_);
        if (GetCapture() != hwnd_ || !IsWindowVisible(hwnd_)) done_ = true;
        MSG message{};
        while (!done_ && IsWindow(owner_) && IsWindow(hwnd_)) {
            const int fetched = GetMessageW(&message, nullptr, 0, 0);
            if (fetched <= 0) {
                if (!fetched) PostQuitMessage(static_cast<int>(message.wParam));
                break;
            }
            if (message.message == WM_KEYDOWN) { Key(message.wParam); continue; }
            if (message.message == WM_SYSKEYDOWN) Finish();
            if (message.message == WM_CHAR || message.message == WM_KEYUP || message.message == WM_SYSCHAR) continue;
            if (message.message == WM_CANCELMODE ||
                (message.message == WM_ACTIVATEAPP && !message.wParam)) Finish();
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        done_ = true;
        page_.Cancel(hwnd_);
        if (GetCapture() == hwnd_) ReleaseCapture();
        foreground_.Release();
        if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
        active_ = nullptr;
    }

private:
    bool Place() {
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
        const auto work = monitor.rcWork;
        const auto pixels = [this](float dips) { return std::lround(dips * scale_); };
        const int width = std::min(pixels(Width), work.right - work.left);
        const int height = std::min(pixels(page_.Bottom({}) + Footer + 26.f), work.bottom - work.top);
        if (width < pixels(330.f) || height < pixels(135.f)) return false;
        widthDips_ = width / scale_;
        heightDips_ = height / scale_;
        RECT widget{};
        if (!GetWindowRect(owner_, &widget) || !PtInRect(&widget, anchor_))
            widget = {anchor_.x, anchor_.y, anchor_.x, anchor_.y};
        const auto rightSpace = work.right - widget.right, leftSpace = widget.left - work.left;
        pointsLeft_ = rightSpace >= width || (leftSpace < width && rightSpace >= leftSpace);
        const auto left = std::clamp(pointsLeft_ ? widget.right - pixels(5.f) : widget.left + pixels(5.f) - width,
            work.left, work.right - width);
        const auto top = std::clamp(anchor_.y - height / 2, work.top, work.bottom - height);
        bounds_ = {left, top, left + width, top + height};
        tip_ = std::clamp((anchor_.y - top) / scale_, 48.f, heightDips_ - 48.f);
        return true;
    }

    bool Prepare() {
        glass_ = {};
        return surface_.EnsureSize(bounds_.right - bounds_.left, bounds_.bottom - bounds_.top) &&
            SUCCEEDED(canvas_.EnsureRenderTarget(hwnd_, dpi_, surface_.Dc())) &&
            glass_.Prepare(canvas_, bounds_, pointsLeft_, tip_);
    }

    PageBounds Bounds() const { return {Side, widthDips_ - Side, heightDips_ - Footer - 26.f, scroll_}; }
    float MaxScroll() const { return std::max(0.f, page_.Bottom(Bounds()) - Bounds().height); }

    template<class Action>
    void Input(Action action) {
        rowInput_ = true;
        const bool handled = action();
        rowInput_ = false;
        if (done_ || closing_ || !IsWindow(hwnd_)) return;
        if (GetCapture() != hwnd_) SetCapture(hwnd_);
        if (GetCapture() != hwnd_) { Finish(); return; }
        if (!handled) return;
        if (!page_.Dragging()) page_.Refresh(language_);
        scroll_ = std::clamp(scroll_, 0.f, MaxScroll());
        Render();
    }

    void Key(WPARAM key) {
        if (key == VK_ESCAPE) { Finish(); return; }
        if (closing_) return;
        if (key == VK_PRIOR || key == VK_NEXT) {
            scroll_ = std::clamp(scroll_ + (key == VK_PRIOR ? -120.f : 120.f), 0.f, MaxScroll());
            Render();
            return;
        }
        Input([&] { return page_.Key(hwnd_, Bounds(), key, scroll_); });
    }

    void Mouse(UINT message, float horizontal, float vertical) {
        if (closing_) return;
        if (page_.Dragging() && (message == WM_MOUSEMOVE || message == WM_LBUTTONUP)) {
            Input([&] { return page_.Drag(hwnd_, Bounds(), horizontal, vertical, message == WM_LBUTTONUP); });
            return;
        }
        if (message != WM_LBUTTONDOWN) return;
        if (horizontal < PopoverGlass::Margin || vertical < PopoverGlass::Margin ||
            horizontal >= widthDips_ - PopoverGlass::Margin || vertical >= heightDips_ - PopoverGlass::Margin ||
            (vertical < ContentTop && horizontal > widthDips_ - 57.f)) {
            Finish();
            return;
        }
        if (vertical < Bounds().height) Input([&] { return page_.Click(hwnd_, Bounds(), horizontal, vertical); });
    }

    void Finish() {
        if (closing_ || done_) return;
        closing_ = true;
        page_.Cancel(hwnd_);
        open_.Retarget(0.f, Clock::now(), MotionValue::Duration(animated_ ? 110 : 0));
        Render();
    }

    bool Render() {
        if (!hwnd_ || done_ || !canvas_.target) return false;
        const auto now = Clock::now();
        if (closing_ && !open_.Active(now)) { done_ = true; ticker_.Pause(); return true; }
        canvas_.BeginFrame(now, animated_);
        auto* target = canvas_.target.Get();
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0u, 0.f));
        glass_.Paint(canvas_);
        const Palette palette;
        canvas_.Text(labels::Text{L"图标收纳", L"圖示收納", L"Organizer"}.For(language_),
            canvas_.semibold.Get(), Side + 10.f, 25.f, widthDips_ - Side - 44.f, 50.f, palette.text);
        const float close = widthDips_ - Side - 15.f;
        canvas_.FillEllipse(close, 38.f, 10.f, 10.f, D2D1::ColorF(0, .06f));
        canvas_.SetBrush(palette.secondary);
        target->DrawLine({close - 4.f, 34.f}, {close + 4.f, 42.f}, canvas_.brush.Get(), 1.5f);
        target->DrawLine({close + 4.f, 34.f}, {close - 4.f, 42.f}, canvas_.brush.Get(), 1.5f);
        const auto bounds = Bounds();
        target->PushAxisAlignedClip({Side, ContentTop, bounds.right, bounds.height}, D2D1_ANTIALIAS_MODE_ALIASED);
        target->SetTransform(D2D1::Matrix3x2F::Translation(0, -scroll_));
        page_.Paint(canvas_, bounds, true);
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        target->PopAxisAlignedClip();
        const auto error = page_.Error();
        if (*error.simplified)
            canvas_.Text(error.For(language_), canvas_.note.Get(), Side + 10.f, bounds.height + 3.f,
                widthDips_ - Side - 10.f, heightDips_ - Footer, D2D1::ColorF(0xbb2b20));
        const auto result = target->EndDraw();
        canvas_.EndFrame();
        const BYTE opacity = static_cast<BYTE>(std::lround(255.f * open_.Value(now)));
        if (FAILED(result) || !surface_.PresentFrame(hwnd_, nullptr, opacity)) { done_ = true; return false; }
        if (open_.Active(now) || canvas_.HasAnimations(now)) {
            ticker_.Run(hwnd_, [this] {
                Render();
                if (done_) ticker_.Pause();
            });
        } else {
            ticker_.Pause();
        }
        return true;
    }

    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM parameter, LPARAM location) {
        auto* self = reinterpret_cast<IconEditor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<IconEditor*>(reinterpret_cast<CREATESTRUCTW*>(location)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, parameter, location);
        switch (message) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (parameter && self->surface_.Dc())
                BitBlt(reinterpret_cast<HDC>(parameter), 0, 0, self->surface_.Width(), self->surface_.Height(),
                    self->surface_.Dc(), 0, 0, SRCCOPY);
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE:
            self->Mouse(message, GET_X_LPARAM(location) / self->scale_, GET_Y_LPARAM(location) / self->scale_);
            return 0;
        case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: self->Finish(); return 0;
        case WM_MOUSEWHEEL:
            self->scroll_ = std::clamp(self->scroll_ - GET_WHEEL_DELTA_WPARAM(parameter) / 120.f * 55.f,
                0.f, self->MaxScroll());
            self->Render();
            return 0;
        case WM_SETTINGCHANGE:
            if (!AnimationsEnabled()) {
                self->animated_ = false;
                self->open_.Snap(self->open_.Target());
                self->Render();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (!self->rowInput_ && reinterpret_cast<HWND>(location) != hwnd) self->Finish();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(parameter) == WA_INACTIVE && !self->rowInput_) self->Finish();
            return 0;
        case WM_SHOWWINDOW: if (!parameter) self->done_ = true; break;
        case WM_CLOSE: case WM_CANCELMODE: case WM_DISPLAYCHANGE: case WM_DPICHANGED:
            self->Finish();
            return 0;
        case WM_DESTROY:
            self->ticker_.Stop();
            self->done_ = true;
            return 0;
        }
        return DefWindowProcW(hwnd, message, parameter, location);
    }

    HWND owner_ = nullptr, hwnd_ = nullptr;
    POINT anchor_{};
    std::string language_;
    const SettingsCanvas* host_ = nullptr;
    IconPage page_;
    SettingsCanvas canvas_;
    PopoverGlass glass_;
    platform::windows::LayeredSurface surface_;
    platform::windows::VBlankTicker ticker_;
    RECT bounds_{};
    UINT dpi_ = 96;
    float scale_ = 1.f, widthDips_ = 0.f, heightDips_ = 0.f, tip_ = 0.f, scroll_ = 0.f;
    MotionValue open_;
    bool pointsLeft_ = false, animated_ = true, closing_ = false, done_ = false, rowInput_ = false;
    platform::windows::ForegroundLease foreground_;
    static inline thread_local HWND active_ = nullptr;
};
}

void ShowOrganizerIconEditor(HWND owner, POINT anchor, DesktopWidgetController& widgets,
    std::string_view language, const SettingsCanvas* host) {
    IconEditor(owner, anchor, widgets, language, host).Run();
}
}
