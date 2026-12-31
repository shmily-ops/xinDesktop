#include "apps/settings-shell/dock/dock_quick_editor.h"

#include "apps/settings-shell/dock/dock_controller.h"
#include "apps/settings-shell/dock/dock_page.h"
#include "apps/settings-shell/material/material_settings.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "platform/windows/dock/dock_menu_anchor.h"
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
constexpr wchar_t WindowClass[] = L"Lume.DockQuickEditor";
constexpr float EditorWidth = 462.f, Side = PopoverGlass::Margin + 10.f, ContentTop = 52.f;
constexpr float Footer = PopoverGlass::Margin + 14.f;

bool AnimationsEnabled() {
    BOOL client = TRUE, menu = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &client, 0);
    SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &menu, 0);
    return client && menu;
}

class DockQuickEditor final {
public:
    DockQuickEditor(HWND owner, POINT anchor, shell::DockSettingsSection section,
        DockController& dock, MaterialSettings& materials, std::string_view language,
        const SettingsCanvas* host)
        : owner_(owner), anchor_(anchor), language_(language), hostCanvas_(host),
          page_(dock, materials, section) {
        page_.Refresh(language_);
    }

    void Run() {
        if (!IsWindow(owner_) || active_ || !canvas_.InitializePopup(language_, hostCanvas_)) return;
        dpi_ = GetDpiForWindow(owner_);
        if (!dpi_) dpi_ = 96;
        scale_ = dpi_ / 96.f;
        if (!Place()) return;

        WNDCLASSEXW cls{sizeof(cls)};
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = Proc;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = WindowClass;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;

        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, WindowClass, L"", WS_POPUP,
            bounds_.left, bounds_.top, bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
            owner_, nullptr, cls.hInstance, this);
        if (!hwnd_) return;
        active_ = hwnd_;
        const UINT actualDpi = GetDpiForWindow(hwnd_);
        if (actualDpi && actualDpi != dpi_) {
            dpi_ = actualDpi;
            scale_ = dpi_ / 96.f;
            if (!Place()) { DestroyWindow(hwnd_); active_ = nullptr; return; }
            SetWindowPos(hwnd_, nullptr, bounds_.left, bounds_.top,
                bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
                SWP_NOACTIVATE | SWP_NOZORDER);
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
            const BOOL fetched = GetMessageW(&message, nullptr, 0, 0);
            if (fetched <= 0) {
                if (!fetched) PostQuitMessage(static_cast<int>(message.wParam));
                break;
            }
            if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) {
                if (message.message == WM_KEYDOWN) { Key(message.wParam); continue; }
                Finish();
            } else if (message.message == WM_CHAR || message.message == WM_KEYUP ||
                       message.message == WM_SYSCHAR) {
                continue;
            }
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
        MONITORINFO info{sizeof(info)};
        const auto monitor = MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoW(monitor, &info)) return false;
        const auto work = info.rcWork;
        const auto px = [this](float dips) { return std::lround(dips * scale_); };
        const int width = std::min(px(EditorWidth), work.right - work.left);
        const float desiredHeight = page_.Bottom({}) + BottomInset();
        const int height = std::min(px(desiredHeight), work.bottom - work.top);
        if (width < px(330.f) || height < px(135.f)) return false;
        widthDips_ = width / scale_;
        heightDips_ = height / scale_;
        if (const auto dock = platform::windows::DockMenuAnchorFor(owner_)) {
            const auto placement = platform::windows::PlaceDockMenu(*dock, anchor_, work, width, height, px(5.f), px(48.f));
            pointsToStart_ = placement.pointsToStart;
            horizontalEdge_ = placement.horizontalEdge;
            tip_ = placement.tip / scale_;
            bounds_ = placement.bounds;
            return true;
        }
        RECT widget{};
        if (!GetWindowRect(owner_, &widget) || !PtInRect(&widget, anchor_))
            widget = {anchor_.x, anchor_.y, anchor_.x, anchor_.y};
        const auto rightSpace = work.right - widget.right;
        const auto leftSpace = widget.left - work.left;
        horizontalEdge_ = false;
        pointsToStart_ = rightSpace >= width || (leftSpace < width && rightSpace >= leftSpace);
        const auto x = std::clamp(pointsToStart_ ? widget.right - px(5.f) : widget.left + px(5.f) - width,
                                  work.left, work.right - width);
        const auto y = std::clamp(anchor_.y - height / 2, work.top, work.bottom - height);
        bounds_ = {x, y, x + width, y + height};
        tip_ = std::clamp((anchor_.y - y) / scale_, 48.f, heightDips_ - 48.f);
        return true;
    }

    bool Prepare() {
        glass_ = {};
        return surface_.EnsureSize(bounds_.right - bounds_.left, bounds_.bottom - bounds_.top) &&
            SUCCEEDED(canvas_.EnsureRenderTarget(hwnd_, dpi_, surface_.Dc())) &&
            glass_.Prepare(canvas_, bounds_, pointsToStart_, tip_, horizontalEdge_);
    }

    float BottomInset() const { return Footer + (*page_.Error().simplified ? 26.f : 0.f); }

    PageBounds ContentBounds() const {
        return {Side, widthDips_ - Side, heightDips_ - BottomInset(), scroll_};
    }

    float MaxScroll() const {
        const auto bounds = ContentBounds();
        return std::max(0.f, page_.Bottom(bounds) - bounds.height);
    }

    template<class Action>
    void Input(Action action) {
        const float previous = page_.Bottom({}) + BottomInset();
        rowInput_ = true;
        const bool handled = action();
        rowInput_ = false;
        if (done_ || closing_ || !IsWindow(hwnd_)) return;
        if (GetCapture() != hwnd_) SetCapture(hwnd_);
        if (GetCapture() != hwnd_) { Finish(); return; }
        if (!handled) return;
        if (page_.Bottom({}) + BottomInset() != previous) {
            if (!Place()) { done_ = true; return; }
            SetWindowPos(hwnd_, nullptr, bounds_.left, bounds_.top,
                bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
                SWP_NOACTIVATE | SWP_NOZORDER);
            if (!Prepare()) { done_ = true; return; }
        }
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
        Input([&] { return page_.Key(hwnd_, ContentBounds(), key, scroll_); });
    }

    void Mouse(UINT message, float x, float y) {
        if (closing_) return;
        const auto bounds = ContentBounds();
        if (page_.Dragging() && (message == WM_MOUSEMOVE || message == WM_LBUTTONUP)) {
            Input([&] { return page_.Drag(hwnd_, bounds, x, y, message == WM_LBUTTONUP); });
            return;
        }
        if (message != WM_LBUTTONDOWN) return;
        if (x < PopoverGlass::Margin || y < PopoverGlass::Margin ||
            x >= widthDips_ - PopoverGlass::Margin || y >= heightDips_ - PopoverGlass::Margin) {
            Finish();
            return;
        }
        if (y < ContentTop && x > widthDips_ - 57.f) { Finish(); return; }
        if (y < bounds.height) Input([&] { return page_.Click(hwnd_, bounds, x, y); });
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
        const auto palette = Palette{};
        canvas_.Text(labels::Dock.For(language_), canvas_.semibold.Get(),
            Side + 10.f, 25.f, widthDips_ - Side - 44.f, 50.f, palette.text);
        const float closeX = widthDips_ - Side - 15.f;
        canvas_.FillEllipse(closeX, 38.f, 10.f, 10.f, D2D1::ColorF(0, .06f));
        canvas_.SetBrush(palette.secondary);
        target->DrawLine({closeX - 4.f, 34.f}, {closeX + 4.f, 42.f}, canvas_.brush.Get(), 1.5f);
        target->DrawLine({closeX + 4.f, 34.f}, {closeX - 4.f, 42.f}, canvas_.brush.Get(), 1.5f);
        const auto bounds = ContentBounds();
        target->PushAxisAlignedClip({Side, ContentTop, bounds.right, bounds.height}, D2D1_ANTIALIAS_MODE_ALIASED);
        target->SetTransform(D2D1::Matrix3x2F::Translation(0, -scroll_));
        page_.Paint(canvas_, bounds, true);
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        target->PopAxisAlignedClip();
        const auto error = page_.Error();
        if (*error.simplified)
            canvas_.Text(error.For(language_), canvas_.body.Get(), Side + 10.f,
                bounds.height + 3.f, widthDips_ - Side - 10.f,
                heightDips_ - Footer, D2D1::ColorF(0xBB2B20));
        const auto hr = target->EndDraw();
        canvas_.EndFrame();
        const BYTE opacity = static_cast<BYTE>(std::lround(255.f * open_.Value(now)));
        if (FAILED(hr) || !surface_.PresentFrame(hwnd_, nullptr, opacity)) { done_ = true; return false; }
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

    static LRESULT CALLBACK Proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<DockQuickEditor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<DockQuickEditor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, wp, lp);
        switch (message) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (wp && self->surface_.Dc())
                BitBlt(reinterpret_cast<HDC>(wp), 0, 0, self->surface_.Width(), self->surface_.Height(),
                    self->surface_.Dc(), 0, 0, SRCCOPY);
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE:
            self->Mouse(message, GET_X_LPARAM(lp) / self->scale_, GET_Y_LPARAM(lp) / self->scale_);
            return 0;
        case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: self->Finish(); return 0;
        case WM_MOUSEWHEEL:
            self->scroll_ = std::clamp(self->scroll_ - GET_WHEEL_DELTA_WPARAM(wp) / 120.f * 55.f,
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
            if (!self->rowInput_ && reinterpret_cast<HWND>(lp) != hwnd) self->Finish();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && !self->rowInput_) self->Finish();
            return 0;
        case WM_SHOWWINDOW: if (!wp) self->done_ = true; break;
        case WM_CLOSE: case WM_CANCELMODE: case WM_DISPLAYCHANGE: case WM_DPICHANGED:
            self->Finish();
            return 0;
        case WM_DESTROY:
            self->ticker_.Stop();
            self->done_ = true;
            return 0;
        }
        return DefWindowProcW(hwnd, message, wp, lp);
    }

    HWND owner_ = nullptr, hwnd_ = nullptr;
    POINT anchor_{};
    std::string language_;
    const SettingsCanvas* hostCanvas_ = nullptr;
    DockPage page_;
    SettingsCanvas canvas_;
    PopoverGlass glass_;
    platform::windows::LayeredSurface surface_;
    platform::windows::VBlankTicker ticker_;
    RECT bounds_{};
    UINT dpi_ = 96;
    float scale_ = 1.f, widthDips_ = 0.f, heightDips_ = 0.f, tip_ = 0.f, scroll_ = 0.f;
    MotionValue open_;
    bool pointsToStart_ = false, horizontalEdge_ = false;
    bool animated_ = true, closing_ = false, done_ = false;
    bool rowInput_ = false;
    platform::windows::ForegroundLease foreground_;
    static inline thread_local HWND active_ = nullptr;
};
}

void ShowDockQuickEditor(HWND owner, POINT anchor, shell::DockSettingsSection section,
                         DockController& dock, MaterialSettings& materials,
                         std::string_view language, const SettingsCanvas* host) {
    DockQuickEditor(owner, anchor, section, dock, materials, language, host).Run();
}
}
