#include "apps/settings-shell/whats_new_popup.h"
#include "apps/settings-shell/general_icons.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "apps/settings-shell/whats_new_content.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace lume::remake {
namespace {
using labels::Text;
constexpr wchar_t WindowClass[] = L"LumeWhatsNew";
constexpr float WindowWidth = 460, WindowHeight = 436;

class WhatsNewWindow final {
public:
    WhatsNewWindow(HWND owner, const SettingsCanvas& host, const std::string& language,
        const std::wstring& version, const std::function<bool()>& saveMarker)
        : owner_(owner), host_(host), language_(language), version_(version), saveMarker_(saveMarker) {}

    bool Run() {
        if (!IsWindow(owner_) || !canvas_.InitializePopup(language_, &host_)) return false;
        RefreshMotionPreference();
        pagePosition_.Snap(0.f);
        WNDCLASSEXW windowClass{sizeof(windowClass)};
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpfnWndProc = Procedure;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.lpszClassName = WindowClass;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        RECT ownerBounds{};
        if (!GetWindowRect(owner_, &ownerBounds) ||
            !GetMonitorInfoW(MonitorFromWindow(owner_, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
        const auto& work = monitor.rcWork;
        dpi_ = std::min({GetDpiForWindow(owner_), static_cast<UINT>((work.right - work.left) * 96 / WindowWidth),
            static_cast<UINT>((work.bottom - work.top) * 96 / WindowHeight)});
        if (!dpi_) return false;
        const int width = MulDiv(static_cast<int>(WindowWidth), dpi_, 96);
        const int height = MulDiv(static_cast<int>(WindowHeight), dpi_, 96);
        const int left = std::clamp((ownerBounds.left + ownerBounds.right - width) / 2,
            work.left, work.right - width);
        const int top = std::clamp((ownerBounds.top + ownerBounds.bottom - height) / 2,
            work.top, work.bottom - height);
        RECT bounds{left, top, left + width, top + height};
        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, WindowClass, L"",
            WS_POPUP, bounds.left, bounds.top, width, height, owner_, nullptr,
            windowClass.hInstance, this);
        if (!hwnd_) return false;
        if (!surface_.EnsureSize(width, height) ||
            FAILED(canvas_.EnsureRenderTarget(hwnd_, dpi_, surface_.Dc())) ||
            !Render()) {
            DestroyWindow(hwnd_);
            return false;
        }
        const bool ownerEnabled = IsWindowEnabled(owner_) != FALSE;
        platform::windows::ForegroundLease foreground;
        foreground.RecordForeground(hwnd_);
        if (ownerEnabled) EnableWindow(owner_, FALSE);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        foreground.Activate();
        SetFocus(hwnd_);
        MSG message{};
        while (!done_ && IsWindow(hwnd_) && IsWindow(owner_)) {
            const int received = GetMessageW(&message, nullptr, 0, 0);
            if (received <= 0) {
                if (!received) PostQuitMessage(static_cast<int>(message.wParam));
                done_ = true;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        ticker_.Stop();
        if (ownerEnabled && IsWindow(owner_)) EnableWindow(owner_, TRUE);
        foreground.Release();
        if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
        if (IsWindow(owner_) && GetForegroundWindow() == owner_) {
            SetActiveWindow(owner_);
            SetFocus(owner_);
        }
        return true;
    }

private:
    void Close() {
        done_ = true;
        ticker_.Pause();
    }

    void RefreshMotionPreference() {
        BOOL enabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        animationsEnabled_ = enabled != FALSE;
        if (!animationsEnabled_) pagePosition_.Snap(static_cast<float>(page_));
    }

    void ChangePage(int page) {
        const int next = std::clamp(page, 0, static_cast<int>(WhatsNewSlides.size()) - 1);
        if (next == page_) return;
        page_ = next;
        saveFailed_ = false;
        pagePosition_.Snap(paintedPagePosition_);
        pagePosition_.Retarget(static_cast<float>(page_), MotionValue::Clock::now(),
            MotionValue::Duration(animationsEnabled_ ? 240 : 0));
        Render();
    }

    void Wheel(int delta) {
        wheelRemainder_ += delta;
        const int pages = wheelRemainder_ / WHEEL_DELTA;
        wheelRemainder_ %= WHEEL_DELTA;
        if (pages) ChangePage(page_ - pages);
    }

    bool Acknowledge() {
        if (saveMarker_ && !saveMarker_()) {
            saveFailed_ = true;
            Render();
            return false;
        }
        Close();
        return true;
    }

    int HitButton(int x, int y) const {
        const float scale = dpi_ / 96.f;
        const float horizontal = x / scale, vertical = y / scale;
        if (std::hypot(horizontal - 19, vertical - 20) <= 9.f) return 2;
        if (vertical < 384.f || vertical > 414.f) return -1;
        if (horizontal >= 20.f && horizontal <= 124.f) return 0;
        if (horizontal >= 328.f && horizontal <= 440.f) return 1;
        return -1;
    }

    void DrawSlide(int page, float offset) {
        const auto& slide = WhatsNewSlides[static_cast<std::size_t>(page)];
        canvas_.target->SetTransform(D2D1::Matrix3x2F::Translation(offset, 0));
        DrawGeneralIcon(canvas_.target.Get(), slide.icon, WindowWidth * .5f - 38, 96, 76);
        canvas_.Text(slide.title.For(language_), host_.hero.Get(), 12, 184,
            WindowWidth - 12, 219, D2D1::ColorF(0x242428));
        canvas_.Text(slide.description.For(language_), canvas_.noteCentered.Get(), 39, 216,
            WindowWidth - 39, 255, D2D1::ColorF(0x646467));
    }

    void Draw(MotionValue::TimePoint now) {
        const float width = WindowWidth, height = WindowHeight;
        const auto color = [](UINT32 rgb, float alpha = 1.f) {
            return D2D1::ColorF(rgb, alpha);
        };
        canvas_.IntroductionPanel(D2D1::RectF(1,1,width-1,height-2));
        canvas_.FillEllipse(19, 20, 7, 7, color(hover_ == 2 ? 0xec4b45 : 0xff5f57));
        if (hover_ == 2) canvas_.Text(L"×", canvas_.centered.Get(), 10, 11, 28, 29, color(0x651a17));
        const auto heading = Text{L"ice 新功能", L"ice 新功能", L"ice What’s New"};
        canvas_.Text(heading.For(language_), canvas_.centered.Get(), 85, 7, width - 85, 33, color(0x28252e));
        canvas_.Text(version_.c_str(), canvas_.detail.Get(), width - 85, 7, width - 20, 33, color(0x74747a));
        const float position = pagePosition_.Value(now);
        paintedPagePosition_ = position;
        const int first = static_cast<int>(std::floor(position));
        const int last = std::min(first + 1, static_cast<int>(WhatsNewSlides.size()) - 1);
        canvas_.target->PushAxisAlignedClip({12, 70, width - 12, 285}, D2D1_ANTIALIAS_MODE_ALIASED);
        for (int page = first; page <= last; ++page)
            DrawSlide(page, (static_cast<float>(page) - position) * (width - 24.f));
        canvas_.target->SetTransform(D2D1::Matrix3x2F::Identity());
        canvas_.target->PopAxisAlignedClip();

        const float dotCenter = width * .5f - (static_cast<float>(WhatsNewSlides.size()) - 1) * 8.f;
        for (std::size_t index = 0; index < WhatsNewSlides.size(); ++index) {
            const float emphasis = 1.f - std::min(1.f, std::abs(position - static_cast<float>(index)));
            const auto channel = [emphasis](float idle, float selected) {
                return (idle + (selected - idle) * emphasis) / 255.f;
            };
            canvas_.FillEllipse(dotCenter + static_cast<float>(index) * 16.f, 380, 3.2f, 3.2f,
                D2D1::ColorF(channel(191, 36), channel(192, 36), channel(196, 40)));
        }

        const float buttonTop = 384, buttonBottom = 414;
        canvas_.FillRoundRect(20, buttonTop, 124, buttonBottom, 15, color(hover_ == 0 ? 0xd6d6dc : 0xe4e4e7));
        const auto hide = Text{L"不再显示", L"不再顯示", L"Don’t show again"};
        canvas_.Text(hide.For(language_), language_ == "en" ? canvas_.noteCentered.Get() : canvas_.centered.Get(), 20, buttonTop, 124, buttonBottom,
            color(0x28252e));
        const float right = width - 20.f;
        canvas_.FillRoundRect(right - 112, buttonTop, right, buttonBottom, 15,
            color(hover_ == 1 ? 0x056bdd : 0x1685f8));
        const auto action = page_ + 1 == static_cast<int>(WhatsNewSlides.size())
            ? Text{L"完成", L"完成", L"Done"}
            : Text{L"继续", L"繼續", L"Continue"};
        canvas_.Text(action.For(language_), canvas_.centered.Get(), right - 112, buttonTop,
            right, buttonBottom, color(0xffffff));
        if (saveFailed_) {
            const auto error = Text{L"无法保存更新提示设置，请重试。", L"無法儲存更新提示設定，請重試。",
                L"Could not save this preference. Try again."};
            canvas_.Text(error.For(language_), canvas_.noteCentered.Get(), 40, 315,
                width - 40, 354, color(0xc6342b));
        }
    }

    bool Render() {
        if (!hwnd_ || done_ || !canvas_.target) return false;
        const auto now = MotionValue::Clock::now();
        auto* target = canvas_.target.Get();
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0u, 0.f));
        Draw(now);
        const HRESULT result = target->EndDraw();
        if (FAILED(result) || !surface_.PresentFrame(hwnd_)) {
            Close();
            return false;
        }
        if (pagePosition_.Active(now)) {
            ticker_.Run(hwnd_, [this] {
                Render();
                if (done_) ticker_.Pause();
            });
        } else {
            ticker_.Pause();
        }
        return true;
    }

    void Click(int x, int y) {
        const int button = HitButton(x, y);
        if (button == 0) {
            Acknowledge();
        } else if (button == 1) {
            if (page_ + 1 == static_cast<int>(WhatsNewSlides.size())) Acknowledge();
            else ChangePage(page_ + 1);
        } else if (button == 2) {
            Close();
        } else {
            const float scale = dpi_ / 96.f;
            const float horizontal = x / scale;
            const float vertical = y / scale;
            const float first = WindowWidth * .5f - (static_cast<float>(WhatsNewSlides.size()) - 1) * 8.f;
            const int index = static_cast<int>(std::lround((horizontal - first) / 16.f));
            if (std::abs(vertical - 380.f) <= 8.f && index >= 0 && index < static_cast<int>(WhatsNewSlides.size())) {
                ChangePage(index);
            }
        }
    }

    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<WhatsNewWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<WhatsNewWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
        switch (message) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (wParam && self->surface_.Dc())
                BitBlt(reinterpret_cast<HDC>(wParam), 0, 0, self->surface_.Width(), self->surface_.Height(),
                    self->surface_.Dc(), 0, 0, SRCCOPY);
            return 0;
        case WM_MOUSEMOVE: {
            const auto hover = self->HitButton(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (hover == self->hover_) return 0;
            self->hover_ = hover;
            self->Render();
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            self->hover_ = -1;
            self->Render();
            return 0;
        case WM_LBUTTONUP:
            self->Click(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MOUSEWHEEL:
            self->Wheel(GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        case WM_MOUSEHWHEEL:
            self->Wheel(-GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        case WM_SETTINGCHANGE:
            self->RefreshMotionPreference();
            self->Render();
            return 0;
        case WM_SHOWWINDOW:
            if (!wParam) self->Close();
            break;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) self->Close();
            else if (wParam == VK_LEFT) self->ChangePage(self->page_ - 1);
            else if (wParam == VK_RIGHT) self->ChangePage(self->page_ + 1);
            else if (wParam == VK_RETURN || wParam == VK_SPACE) {
                if (self->page_ + 1 == static_cast<int>(WhatsNewSlides.size())) self->Acknowledge();
                else self->ChangePage(self->page_ + 1);
            }
            return 0;
        case WM_CLOSE:
            self->Close();
            return 0;
        case WM_DESTROY:
            self->Close();
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HWND owner_{}, hwnd_{};
    const SettingsCanvas& host_;
    std::string language_;
    std::wstring version_;
    SettingsCanvas canvas_;
    platform::windows::LayeredSurface surface_;
    platform::windows::VBlankTicker ticker_;
    MotionValue pagePosition_;
    float paintedPagePosition_ = 0.f;
    int page_ = 0, hover_ = -1, wheelRemainder_ = 0;
    UINT dpi_ = 96;
    bool done_ = false, saveFailed_ = false, animationsEnabled_ = true;
    std::function<bool()> saveMarker_;
};
}

bool ShowWhatsNew(HWND owner, const SettingsCanvas& host, const std::string& language,
    const std::wstring& version, const std::function<bool()>& saveMarker) {
    if (!IsWindow(owner)) return false;
    WhatsNewWindow popup(owner, host, language, version, saveMarker);
    return popup.Run();
}
}
