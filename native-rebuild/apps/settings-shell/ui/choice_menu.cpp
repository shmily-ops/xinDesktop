#include "apps/settings-shell/ui/choice_menu.h"
#include "apps/settings-shell/ui/settings_canvas.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace lume::remake {
namespace {
constexpr wchar_t MenuClass[] = L"Lume.Remake.ChoiceMenu.v1";
constexpr UINT_PTR FrameTimer = 0x43D1;
constexpr float Shadow = 6.f, Padding = 5.f, RowHeight = 30.f;
constexpr double OpenDuration = 180., CloseDuration = 100., HoverDuration = 110.;

double Now() { return static_cast<double>(GetTickCount64()); }
float Ease(float value) {
    value = std::clamp(value, 0.f, 1.f);
    return 1.f - std::pow(1.f - value, 3.f);
}
bool AnimationsEnabled() {
    BOOL client = TRUE, menu = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &client, 0)) client = TRUE;
    if (!SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &menu, 0)) menu = TRUE;
    return client && menu;
}

class ChoiceMenu final {
public:
    ChoiceMenu(HWND owner, const RECT& anchor, const std::vector<std::wstring>& options,
        int selected, std::string_view language)
        : owner_(owner), anchor_(anchor), options_(options), language_(language),
          selected_(selected), hot_(std::clamp(selected, 0, static_cast<int>(options.size()) - 1)) {}

    void Multi(int mask, std::wstring title, std::wstring hint, std::function<bool(int)> commit) {
        mask_ = mask;
        title_ = std::move(title);
        hint_ = std::move(hint);
        commit_ = std::move(commit);
        heading_ = 62.f;
    }

    int Run() {
        if (!IsWindow(owner_) || options_.empty() || !canvas_.Initialize(language_)) return -1;
        ownerVisible_ = IsWindowVisible(owner_) != FALSE;
        dpi_ = GetDpiForWindow(owner_);
        if (!dpi_) dpi_ = 96;
        scale_ = static_cast<float>(dpi_) / 96.f;
        animated_ = AnimationsEnabled();
        if (!Place()) return -1;
        WNDCLASSEXW cls{sizeof(cls)};
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = WindowProc;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = MenuClass;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return -1;
        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            MenuClass, L"", WS_POPUP, bounds_.left, bounds_.top,
            bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
            owner_, nullptr, cls.hInstance, this);
        if (!hwnd_) return -1;
        const UINT actualDpi = GetDpiForWindow(hwnd_);
        if (actualDpi && actualDpi != dpi_) {
            dpi_ = actualDpi;
            scale_ = static_cast<float>(dpi_) / 96.f;
            if (!Place()) {
                DestroyWindow(hwnd_);
                return -1;
            }
        }
        const auto subclassId = reinterpret_cast<UINT_PTR>(this);
        if (!SetWindowSubclass(owner_, OwnerProc, subclassId, reinterpret_cast<DWORD_PTR>(this))) {
            DestroyWindow(hwnd_);
            return -1;
        }
        start_ = Now();
        progress_ = animated_ ? 0.f : 1.f;
        hoverY_ = targetHoverY_ = hot_ * RowHeight;
        Render();
        if (!done_) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetCapture(hwnd_);
            if (GetCapture() != hwnd_) Finish(-1, true);
        }
        RefreshTimer();
        int quitCode = 0;
        bool quit = false;
        MSG message{};
        while (!done_) {
            const BOOL fetched = GetMessageW(&message, nullptr, 0, 0);
            if (fetched <= 0) {
                quit = fetched == 0;
                quitCode = static_cast<int>(message.wParam);
                Finish(-1, true);
                break;
            }
            if (!IsWindow(owner_) || (ownerVisible_ &&
                (!IsWindowVisible(owner_) || IsIconic(owner_)))) {
                Finish(-1, true);
            }
            if (done_) break;
            if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) {
                if (message.message == WM_SYSKEYDOWN) {
                    Finish(-1, true);
                } else {
                    Key(message.wParam);
                    continue;
                }
            }
            if (message.message == WM_CHAR || message.message == WM_SYSCHAR ||
                message.message == WM_KEYUP) continue;
            if (message.message == WM_CANCELMODE ||
                (message.message == WM_ACTIVATEAPP && !message.wParam)) {
                Finish(-1, true);
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (IsWindow(owner_)) RemoveWindowSubclass(owner_, OwnerProc, subclassId);
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (IsWindow(hwnd_)) {
            KillTimer(hwnd_, FrameTimer);
            DestroyWindow(hwnd_);
        }
        canvas_.Reset();
        surface_.Release();
        if (tab_ && IsWindow(owner_) && !quit) PostMessageW(owner_, WM_KEYDOWN, VK_TAB, 0);
        if (quit) PostQuitMessage(quitCode);
        return IsWindow(owner_) ? result_ : -1;
    }

private:
    bool Place() {
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor))
            return false;
        const RECT work = monitor.rcWork;
        const int margin = static_cast<int>(std::ceil(8.f * scale_));
        const int availableWidth = std::max(1L, work.right - work.left - margin * 2);
        float width = std::clamp(static_cast<float>(anchor_.right - anchor_.left) / scale_,
            174.f, 270.f);
        Microsoft::WRL::ComPtr<IDWriteFactory> factory;
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(factory.GetAddressOf())))) {
            for (const auto& label : options_) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
                if (SUCCEEDED(factory->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()),
                    canvas_.body.Get(), 1200.f, RowHeight, &layout))) {
                    DWRITE_TEXT_METRICS metrics{};
                    if (SUCCEEDED(layout->GetMetrics(&metrics)))
                        width = std::max(width, metrics.widthIncludingTrailingWhitespace + 58.f);
                }
            }
        }
        if (commit_) width = 292.f;
        const int widthPixels = std::min(availableWidth,
            static_cast<int>(std::ceil(std::min(width, 440.f) * scale_)));
        const float desired = heading_ + static_cast<float>(options_.size()) * RowHeight +
            (Shadow + Padding) * 2.f;
        const int desiredPixels = static_cast<int>(std::ceil(std::min(desired, 430.f) * scale_));
        const int gap = static_cast<int>(std::ceil(3.f * scale_));
        const int below = std::max(0L, work.bottom - margin - anchor_.bottom - gap);
        const int above = std::max(0L, anchor_.top - gap - work.top - margin);
        above_ = below < desiredPixels && above > below;
        const int room = above_ ? above : below;
        const int heightPixels = std::min(desiredPixels, std::max(room,
            std::min(desiredPixels, static_cast<int>((work.bottom - work.top) / 2))));
        if (widthPixels <= 0 || heightPixels <= 0) return false;
        const int x = std::clamp(anchor_.right - widthPixels,
            work.left + margin, work.right - margin - widthPixels);
        const int y = std::clamp(above_ ? anchor_.top - gap - heightPixels : anchor_.bottom + gap,
            work.top + margin, work.bottom - margin - heightPixels);
        bounds_ = {x, y, x + widthPixels, y + heightPixels};
        width_ = static_cast<float>(widthPixels) / scale_;
        height_ = static_cast<float>(heightPixels) / scale_;
        viewport_ = std::max(1.f, height_ - heading_ - (Shadow + Padding) * 2.f);
        ScrollTo(hot_);
        return true;
    }

    void ScrollTo(int index) {
        const float y = index * RowHeight;
        if (y < scroll_) scroll_ = y;
        if (y + RowHeight > scroll_ + viewport_) scroll_ = y + RowHeight - viewport_;
        scroll_ = std::clamp(scroll_, 0.f,
            std::max(0.f, static_cast<float>(options_.size()) * RowHeight - viewport_));
    }

    int Hit(POINT point) const {
        if (!hwnd_) return -1;
        ScreenToClient(hwnd_, &point);
        const float x = static_cast<float>(point.x) / scale_;
        const float offset = above_ ? height_ - currentHeight_ : 0.f;
        const float y = static_cast<float>(point.y) / scale_ + offset;
        if (x < Shadow || x >= width_ - Shadow ||
            y < Shadow + Padding || y >= height_ - Shadow - Padding) return -1;
        if (y < Shadow + Padding + heading_) return -2;
        const int index = static_cast<int>((y - Shadow - Padding - heading_ + scroll_) / RowHeight);
        return index >= 0 && index < static_cast<int>(options_.size()) ? index : -1;
    }

    void Hover(int index) {
        if (closing_ || index == hot_) return;
        TickValues();
        hot_ = index;
        fromHoverY_ = hoverY_;
        targetHoverY_ = index < 0 ? hoverY_ : index * RowHeight;
        fromHoverAlpha_ = hoverAlpha_;
        targetHoverAlpha_ = index < 0 ? 0.f : 1.f;
        hoverStart_ = Now();
        if (!animated_) {
            hoverY_ = targetHoverY_;
            hoverAlpha_ = targetHoverAlpha_;
        }
        Render();
        RefreshTimer();
    }

    void Key(WPARAM key) {
        if (closing_) return;
        const int count = static_cast<int>(options_.size());
        int next = hot_ < 0 ? std::clamp(selected_, 0, count - 1) : hot_;
        switch (key) {
        case VK_UP: next = (next + count - 1) % count; break;
        case VK_DOWN: next = (next + 1) % count; break;
        case VK_HOME: next = 0; break;
        case VK_END: next = count - 1; break;
        case VK_PRIOR: next = std::max(0, next - std::max(1, static_cast<int>(viewport_ / RowHeight))); break;
        case VK_NEXT: next = std::min(count - 1, next + std::max(1, static_cast<int>(viewport_ / RowHeight))); break;
        case VK_RETURN: case VK_SPACE: Select(next); return;
        case VK_TAB: tab_ = true; Finish(-1, true); return;
        case VK_ESCAPE: Finish(-1); return;
        default: return;
        }
        ScrollTo(next);
        Hover(next);
        Render();
    }

    void Select(int index) {
        if (closing_ || done_ || index < 0) return;
        if (!commit_) { Finish(index); return; }
        const int proposed=mask_ ^ (1<<index);
        if (commit_(proposed)) mask_=proposed;
        else { Finish(-1); return; }
        Render();
        RefreshTimer();
    }

    void Finish(int result, bool immediate = false) {
        if (done_) return;
        if (closing_ && result >= 0) return;
        TickValues();
        result_ = result;
        closing_ = true;
        fromProgress_ = progress_;
        start_ = Now();
        if (!animated_ || immediate) {
            done_ = true;
            if (hwnd_) KillTimer(hwnd_, FrameTimer);
        } else {
            RefreshTimer();
        }
    }

    void TickValues() {
        const double now = Now();
        if (closing_) {
            const float t = animated_ ? static_cast<float>((now - start_) / CloseDuration) : 1.f;
            progress_ = fromProgress_ * (1.f - Ease(t));
            if (t >= 1.f) done_ = true;
        } else {
            progress_ = animated_ ? Ease(static_cast<float>((now - start_) / OpenDuration)) : 1.f;
        }
        const float hover = animated_ ? Ease(static_cast<float>((now - hoverStart_) / HoverDuration)) : 1.f;
        hoverY_ = fromHoverY_ + (targetHoverY_ - fromHoverY_) * hover;
        hoverAlpha_ = fromHoverAlpha_ + (targetHoverAlpha_ - fromHoverAlpha_) * hover;
    }

    void RefreshTimer() {
        if (!hwnd_) return;
        const bool moving = !done_ && (closing_ || progress_ < 1.f ||
            std::abs(hoverY_ - targetHoverY_) > .01f ||
            std::abs(hoverAlpha_ - targetHoverAlpha_) > .001f || canvas_.HasAnimations(MotionValue::Clock::now()));
        if (moving) {
            if (!SetTimer(hwnd_, FrameTimer, 15, nullptr)) {
                animated_ = false;
                TickValues();
                Render();
            }
        } else KillTimer(hwnd_, FrameTimer);
    }

    void Render() {
        if (!hwnd_ || done_) return;
        const int fullPixels = bounds_.bottom - bounds_.top;
        const int minimum = std::min(fullPixels, static_cast<int>(std::ceil(15.f * scale_)));
        const int pixels = std::clamp(static_cast<int>(std::lround(
            minimum + (fullPixels - minimum) * progress_)), 1, fullPixels);
        const int y = above_ ? bounds_.bottom - pixels : bounds_.top;
        SetWindowPos(hwnd_, nullptr, bounds_.left, y, bounds_.right - bounds_.left, pixels,
            SWP_NOZORDER | SWP_NOACTIVATE);
        currentHeight_ = static_cast<float>(pixels) / scale_;
        if (!surface_.EnsureSize(static_cast<unsigned>(bounds_.right - bounds_.left),
                static_cast<unsigned>(pixels)) ||
            FAILED(canvas_.EnsureRenderTarget(hwnd_, dpi_, surface_.Dc()))) {
            Finish(-1, true);
            return;
        }
        auto* target = canvas_.target.Get();
        canvas_.BeginFrame(MotionValue::Clock::now(), animated_, 1);
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        target->Clear(D2D1::ColorF(0x000000u, 0.f));
        target->SetTransform(D2D1::Matrix3x2F::Translation(0.f,
            above_ ? currentHeight_ - height_ : 0.f));
        for (float inset = 0.f; inset < Shadow; inset += 1.f)
            canvas_.FillRoundRect(inset, inset + 1.f, width_ - inset, height_ - inset,
                12.f, D2D1::ColorF(0x000000, .012f));
        canvas_.FillRoundRect(Shadow, Shadow, width_ - Shadow, height_ - Shadow,
            8.f, D2D1::ColorF(0xFCFCFC));
        canvas_.DrawRoundRect(Shadow + .5f, Shadow + .5f, width_ - Shadow - .5f,
            height_ - Shadow - .5f, 7.5f, D2D1::ColorF(0x000000, .13f));
        if (commit_) {
            canvas_.Text(title_.c_str(),canvas_.semibold.Get(),Shadow+14,Shadow+7,width_-Shadow-12,Shadow+28,Palette{}.text);
            canvas_.Text(hint_.c_str(),canvas_.note.Get(),Shadow+14,Shadow+30,width_-Shadow-13,Shadow+65,Palette{}.secondary);
        }
        target->PushAxisAlignedClip(D2D1::RectF(Shadow + 1.f, Shadow + Padding + heading_,
            width_ - Shadow - 1.f, height_ - Shadow - Padding), D2D1_ANTIALIAS_MODE_ALIASED);
        const float top = Shadow + Padding + heading_;
        if (hoverAlpha_ > .001f) {
            const float rowY = top + hoverY_ - scroll_;
            canvas_.FillRoundRect(Shadow + 4.f, rowY + 1.f, width_ - Shadow - 4.f,
                rowY + RowHeight - 1.f, 5.f, D2D1::ColorF(0x3478F6, .14f * hoverAlpha_));
        }
        const int first = std::max(0, static_cast<int>(scroll_ / RowHeight));
        const int last = std::min(static_cast<int>(options_.size()),
            static_cast<int>(std::ceil((scroll_ + viewport_) / RowHeight)));
        for (int index = first; index < last; ++index) {
            const float rowY = top + index * RowHeight - scroll_;
            if (commit_) {
                if (index) canvas_.Divider(Shadow+13,rowY,width_-Shadow-13);
                canvas_.Text(options_[index].c_str(),canvas_.body.Get(),Shadow+14,rowY,width_-Shadow-62,rowY+RowHeight,Palette{}.text);
                canvas_.Toggle(width_-Shadow-3,rowY+RowHeight/2,(mask_ & (1<<index))!=0,false,index+1);
                continue;
            }
            if (index == selected_) {
                canvas_.SetBrush(Palette{}.text);
                target->DrawLine({Shadow + 10.f, rowY + 15.f}, {Shadow + 13.f, rowY + 18.f},
                    canvas_.brush.Get(), 1.6f);
                target->DrawLine({Shadow + 13.f, rowY + 18.f}, {Shadow + 19.f, rowY + 11.f},
                    canvas_.brush.Get(), 1.6f);
            }
            canvas_.Text(options_[index].c_str(), canvas_.body.Get(), Shadow + 27.f, rowY,
                width_ - Shadow - 14.f, rowY + RowHeight, Palette{}.text);
        }
        target->PopAxisAlignedClip();
        if (static_cast<float>(options_.size()) * RowHeight > viewport_) {
            const float track = viewport_ - 4.f;
            const float thumb = std::max(18.f, track * viewport_ /
                (static_cast<float>(options_.size()) * RowHeight));
            const float position = scroll_ / (static_cast<float>(options_.size()) * RowHeight - viewport_);
            canvas_.FillRoundRect(width_ - Shadow - 6.f, top + 2.f + (track - thumb) * position,
                width_ - Shadow - 3.f, top + 2.f + (track - thumb) * position + thumb, 1.5f,
                D2D1::ColorF(0x000000, .25f));
        }
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        const HRESULT drawn = target->EndDraw();
        canvas_.EndFrame();
        if (FAILED(drawn) || !surface_.PresentFrame(hwnd_, nullptr,
            static_cast<BYTE>(std::lround(255.f * progress_)))) {
            Finish(-1, true);
        }
    }

    static LRESULT CALLBACK OwnerProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
        UINT_PTR id, DWORD_PTR reference) {
        auto* self = reinterpret_cast<ChoiceMenu*>(reference);
        if (message == WM_NCDESTROY || message == WM_CANCELMODE ||
            (message == WM_ACTIVATEAPP && !wp) ||
            (message == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) ||
            (message == WM_ENABLE && !wp) ||
            (message == WM_SHOWWINDOW && !wp && self->ownerVisible_) ||
            (message == WM_WINDOWPOSCHANGED && self->ownerVisible_ &&
                (reinterpret_cast<WINDOWPOS*>(lp)->flags & SWP_HIDEWINDOW)) ||
            message == WM_MOVE || message == WM_SIZE || message == WM_DPICHANGED ||
            message == WM_DISPLAYCHANGE) self->Finish(-1, true);
        if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, OwnerProc, id);
        return DefSubclassProc(hwnd, message, wp, lp);
    }

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ChoiceMenu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<ChoiceMenu*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, wp, lp);
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            self->Render();
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_PRINTCLIENT:
            if (wp && self->surface_.Dc())
                BitBlt(reinterpret_cast<HDC>(wp), 0, 0, static_cast<int>(self->surface_.Width()),
                    static_cast<int>(self->surface_.Height()), self->surface_.Dc(), 0, 0, SRCCOPY);
            return 0;
        case WM_TIMER:
            if (wp == FrameTimer) {
                self->TickValues();
                self->Render();
                self->RefreshTimer();
                return 0;
            }
            break;
        case WM_SETTINGCHANGE:
            if (!AnimationsEnabled()) {
                self->animated_ = false;
                self->TickValues();
                self->Render();
                self->RefreshTimer();
            }
            return 0;
        case WM_MOUSEMOVE: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            self->Hover(self->Hit(point));
            return 0;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            self->pressed_ = self->Hit(point);
            if (message != WM_LBUTTONDOWN || self->pressed_ == -1) self->Finish(-1);
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &point);
            const int index = self->Hit(point);
            if (self->pressed_ >= 0 && self->pressed_ == index) self->Select(index);
            self->pressed_ = -1;
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (self->closing_) return 0;
            self->wheel_ += GET_WHEEL_DELTA_WPARAM(wp);
            const int steps = self->wheel_ / WHEEL_DELTA;
            self->wheel_ %= WHEEL_DELTA;
            self->scroll_ = std::clamp(self->scroll_ - steps * RowHeight * 3.f, 0.f,
                std::max(0.f, static_cast<float>(self->options_.size()) * RowHeight - self->viewport_));
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            self->Hover(self->Hit(point));
            self->Render();
            return 0;
        }
        case WM_KEYDOWN: self->Key(wp); return 0;
        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lp) != hwnd) self->Finish(-1, true);
            return 0;
        case WM_CANCELMODE: case WM_CLOSE: self->Finish(-1, true); return 0;
        case WM_ACTIVATEAPP:
            if (!wp) self->Finish(-1, true);
            return 0;
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: self->Finish(-1, true); return 0;
        case WM_DESTROY:
            self->done_ = true;
            KillTimer(hwnd, FrameTimer);
            return 0;
        default: break;
        }
        return DefWindowProcW(hwnd, message, wp, lp);
    }

    HWND owner_ = nullptr, hwnd_ = nullptr;
    RECT anchor_{}, bounds_{};
    const std::vector<std::wstring> options_;
    const std::string language_;
    SettingsCanvas canvas_;
    lume::platform::windows::LayeredSurface surface_;
    UINT dpi_ = 96;
    float scale_ = 1.f, width_ = 0.f, height_ = 0.f, currentHeight_ = 0.f;
    float viewport_ = 0.f, scroll_ = 0.f, progress_ = 0.f, fromProgress_ = 0.f;
    float hoverY_ = 0.f, fromHoverY_ = 0.f, targetHoverY_ = 0.f;
    float hoverAlpha_ = 1.f, fromHoverAlpha_ = 1.f, targetHoverAlpha_ = 1.f;
    double start_ = 0., hoverStart_ = 0.;
    int selected_ = -1, hot_ = -1, pressed_ = -1, result_ = -1, wheel_ = 0;
    bool above_ = false, animated_ = true, closing_ = false, done_ = false;
    bool ownerVisible_ = false, tab_ = false;
    int mask_ = 0;
    float heading_ = 0;
    std::wstring title_, hint_;
    std::function<bool(int)> commit_;
};
}

int TrackChoiceMenu(HWND owner, const RECT& anchorScreen, const std::vector<std::wstring>& options,
    int selected, std::string_view language) {
    if (options.empty() || options.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return -1;
    ChoiceMenu menu(owner, anchorScreen, options, selected, language);
    return menu.Run();
}

void TrackMultiChoiceMenu(HWND owner, const RECT& anchorScreen, const std::vector<std::wstring>& options,
    int mask, std::string_view language, std::wstring title, std::wstring hint, std::function<bool(int)> commit) {
    if (options.empty() || options.size()>30 || !commit) return;
    ChoiceMenu menu(owner,anchorScreen,options,0,language);
    menu.Multi(mask,std::move(title),std::move(hint),std::move(commit));
    menu.Run();
}

} // namespace lume::remake
