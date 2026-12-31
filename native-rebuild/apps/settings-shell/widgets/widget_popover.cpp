#include "apps/settings-shell/widgets/widget_popover.h"
#include "apps/shell/widget_style_access.h"
#include "apps/settings-shell/widgets/widget_color_panel.h"
#include "apps/settings-shell/widgets/widget_popover_art.h"
#include "apps/settings-shell/widgets/widget_popover_glass.h"
#include "apps/settings-shell/ui/choice_menu.h"
#include "platform/windows/dock/dock_menu_anchor.h"
#include "platform/windows/ui/vblank_ticker.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace lume::remake {
namespace {
using namespace popover;
using Items = std::vector<Entry>;
using Clock = MotionValue::Clock;
constexpr wchar_t ClassName[] = L"IceWidgetPopover";
constexpr float Margin = PopoverGlass::Margin, Inset = Margin + 21;
constexpr float Top = Margin + 17, Footer = Margin + 64, Row = 36, Choice = 30;
constexpr UINT_PTR Hint = 2;
constexpr std::array<Role, 4> Tools{Role::Lock, Role::Create, Role::Settings, Role::Close};
thread_local std::string language;
thread_local HWND active = nullptr;
thread_local const SettingsCanvas* hostCanvas = nullptr;
thread_local HWND colorOwner = nullptr;
thread_local POINT colorAnchor{};

bool Animate() {
    BOOL ui = TRUE, menu = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &ui, 0);
    SystemParametersInfoW(SPI_GETMENUANIMATION, 0, &menu, 0);
    return ui && menu;
}

struct Page {
    const Entry* parent = nullptr;
    int first = 0, focus = -1;
};

class Popover final {
public:
    Popover(HWND owner, POINT at, WidgetColorPanel& panel)
        : owner_(owner), at_(at), lang_(language), panel_(&panel) {}
    Popover(HWND owner, POINT at, const Items& entries) : owner_(owner), at_(at), lang_(language) {
        for (const auto& entry : entries) {
            const auto tool = std::find(Tools.begin(), Tools.end(), entry.role);
            if (tool != Tools.end()) tools_[tool - Tools.begin()] = &entry;
            else if (entry.role != Role::Separator) rows_.push_back(&entry);
        }
        toolCount_ = static_cast<int>(std::remove(tools_.begin(), tools_.end(), nullptr) - tools_.begin());
    }

    std::optional<UINT> Run() {
        if (!IsWindow(owner_) || active) return 0u;
        if (!panel_ && (!toolCount_ || rows_.empty())) return {};
        if (!canvas_.InitializePopup(lang_, hostCanvas)) return {};
        WNDCLASSEXW cls{sizeof(cls)};
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpfnWndProc = Proc;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = ClassName;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return {};
        if (!Place(GetDpiForWindow(owner_))) return {};
        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, ClassName, L"", WS_POPUP,
            rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top,
            owner_, nullptr, cls.hInstance, this);
        if (!hwnd_) return {};
        active = hwnd_;
        const auto result = Present();
        if (GetCapture() == hwnd_) ReleaseCapture();
        foreground_.Release();
        if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
        active = nullptr;
        return IsWindow(owner_) ? result : std::optional<UINT>{0};
    }

private:
    bool Place(UINT dpi) {
        dpi_ = dpi ? dpi : 96;
        scale_ = dpi_ / 96.f;
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(MonitorFromPoint(at_, MONITOR_DEFAULTTONEAREST), &info)) return false;
        const auto work = info.rcWork;
        if (panel_) {
            const int fit = std::min(MulDiv(work.bottom-work.top-1, 96, WidgetColorPanel::Height),
                                     MulDiv(work.right-work.left-1, 96, WidgetColorPanel::Width));
            if (fit < 64) return false;
            dpi_ = std::min(dpi_, static_cast<UINT>(fit));
            scale_ = dpi_ / 96.f;
        }
        const auto px = [this](float dips) { return std::lround(dips * scale_); };
        const auto w = std::min(px(284 + Margin * 2), work.right - work.left);
        const auto space = (work.bottom - work.top) / scale_;
        visible_ = std::min(int(rows_.size()), int((space - Top - Footer) / Row));
        if ((!panel_ && visible_ < 1) || w < px(260)) return false;
        const auto h = std::min(work.bottom - work.top, px(panel_ ? WidgetColorPanel::Height : Top + Footer + visible_ * Row));
        width_ = w / scale_;
        height_ = h / scale_;
        if (const auto dock = platform::windows::DockMenuAnchorFor(owner_)) {
            const auto placement = platform::windows::PlaceDockMenu(*dock, at_, work, w, h, px(5), px(Margin + 33));
            pointsToStart_ = placement.pointsToStart;
            horizontalEdge_ = placement.horizontalEdge;
            tip_ = placement.tip / scale_;
            rect_ = placement.bounds;
            return true;
        }
        RECT widget{};
        if (!GetWindowRect(owner_, &widget) || !PtInRect(&widget, at_) ||
            (panel_ && !GetPropW(owner_, lume::window_ids::LayerRoleProp))) widget = {at_.x, at_.y, at_.x, at_.y};
        const auto rightSpace = work.right - widget.right, leftSpace = widget.left - work.left;
        horizontalEdge_ = false;
        pointsToStart_ = rightSpace >= w || (leftSpace < w && rightSpace >= leftSpace);
        const auto x = std::clamp(pointsToStart_ ? widget.right - px(5) : widget.left + px(5) - w,
                                  work.left, work.right - w);
        const auto y = std::clamp(at_.y - h / 2, work.top, work.bottom - h);
        tip_ = std::clamp((at_.y - y) / scale_, Margin + 33, height_ - Margin - 33);
        rect_ = {x, y, x + w, y + h};
        return true;
    }

    std::optional<UINT> Present() {
        const UINT actual = GetDpiForWindow(hwnd_);
        if (actual && actual != dpi_) {
            if (!Place(actual)) return {};
            SetWindowPos(hwnd_, nullptr, rect_.left, rect_.top, rect_.right - rect_.left,
                rect_.bottom - rect_.top, SWP_NOACTIVATE | SWP_NOZORDER);
        }
        if (!surface_.EnsureSize(rect_.right - rect_.left, rect_.bottom - rect_.top) ||
            FAILED(canvas_.EnsureRenderTarget(hwnd_, dpi_, surface_.Dc())) ||
            !glass_.Prepare(canvas_, rect_, pointsToStart_, tip_, horizontalEdge_)) return {};
        namespace layer = platform::windows::window_layer;
        const bool editor = panel_ && !GetPropW(owner_, lume::window_ids::LayerRoleProp);
        if (!layer::Register(hwnd_, editor ? layer::Kind::Editor : layer::Kind::Popup, owner_)) return {};
        if (done_) return 0u;
        animated_ = Animate();
        open_.Snap(animated_ ? 0.f : 1.f);
        open_.Retarget(1, Clock::now(), MotionValue::Duration(185));
        if (!Render()) return {};
        foreground_.RecordForeground(hwnd_);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (!IsWindowVisible(hwnd_) || done_) return 0u;
        foreground_.Activate();
        SetCapture(hwnd_);
        if (GetCapture() != hwnd_) return 0u;
        MSG msg{};
        while (!done_ && IsWindow(owner_) && IsWindow(hwnd_)) {
            const int got = GetMessageW(&msg, nullptr, 0, 0);
            if (got <= 0) {
                if (!got) PostQuitMessage(static_cast<int>(msg.wParam));
                return 0u;
            }
            if (msg.message == WM_KEYDOWN) { Key(msg.wParam); continue; }
            if (msg.message == WM_SYSKEYDOWN) Cancel();
            if (msg.message == WM_KEYUP || msg.message == WM_CHAR) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return result_;
    }

    int RowCount() const { return static_cast<int>(rows_.size()); }
    int Count() const { return page_.parent ? int(page_.parent->children.size()) + 1 : RowCount() + toolCount_; }
    int ChoiceCount() const { return std::max(1, int((height_ - Top - Margin - 14 - Choice) / Choice)); }
    float Step() const { return (width_ - 2 * Inset + 10) / toolCount_; }
    const Entry* Item(int i) const {
        if (i < 0 || i >= Count()) return nullptr;
        if (page_.parent) return i ? &page_.parent->children[i - 1] : nullptr;
        return i < RowCount() ? rows_[i] : tools_[i - RowCount()];
    }
    bool Enabled(int i) const {
        const auto* item = Item(i);
        return item ? item->enabled && item->role != Role::Separator : page_.parent && i == 0;
    }
    int Hit(float x, float y) const {
        if (x < Inset - 6 || x >= width_ - Inset + 6 || y < Top) return -1;
        if (page_.parent) {
            if (y < Top + Choice) return 0;
            const int i = int((y - Top) / Choice);
            return i <= ChoiceCount() && i + page_.first < Count() ? page_.first + i : -1;
        }
        const int i = int((y - Top) / Row);
        if (i < visible_) return page_.first + i;
        if (y < height_ - 69 || y > height_ - 31 || x < Inset) return -1;
        const int tool = int((x - Inset) / Step());
        return tool < toolCount_ && x - Inset - tool * Step() <= Step() - 10 ? RowCount() + tool : -1;
    }

    void Cancel() { result_ = 0; done_ = true; }
    void Finish(UINT command) {
        if (closing_ || done_) return;
        result_ = command;
        closing_ = true;
        open_.Retarget(0, Clock::now(), MotionValue::Duration(animated_ ? 110 : 0));
        Render();
    }

    void Reveal() {
        int i = page_.focus;
        if (page_.parent) --i;
        if (i < 0 || (!page_.parent && i >= RowCount())) return;
        const int visible = page_.parent ? ChoiceCount() : visible_;
        page_.first = std::clamp(page_.first, std::max(0, i - visible + 1), i);
    }
    void ChangePage(bool back) {
        if (back) {
            page_ = history_.back();
            history_.pop_back();
        } else {
            history_.push_back(page_);
            page_ = {Item(page_.focus), 0, 1};
            for (int i = 1; i < Count(); ++i) if (Item(i)->checked) { page_.focus = i; break; }
            Reveal();
        }
        hover_ = pressed_ = -1;
        slide_.Snap(back ? -12.f : 12.f);
        slide_.Retarget(0, Clock::now(), MotionValue::Duration(animated_ ? 155 : 0));
        Render();
    }
    bool Dropdown(const Entry& item) const {
        return (item.role == Role::Material || item.role == Role::Style || item.role == Role::Position ||
                item.role == Role::Display) &&
            !item.children.empty() &&
            std::all_of(item.children.begin(), item.children.end(), [](const auto& child) {
                return child.enabled && child.role != Role::Separator && child.children.empty() && !child.color;
            });
    }
    float ChoiceWidth(const Entry& item, bool hasValue) const {
        if (!hasValue) return 31.f;
        if (lang_ != "en") return 112.f;
        return item.role == Role::Position ? 156.f : 128.f;
    }
    void OpenDropdown(int index) {
        const auto& item = *Item(index);
        std::vector<std::wstring> options;
        int selected = -1;
        for (const auto& child : item.children) {
            if (child.checked) selected = static_cast<int>(options.size());
            options.push_back(Label(child, lang_));
            // The panel command range is shared by music and several other widgets.
            if ((item.label == L"时间样式" && shell::MemberClockStyle(static_cast<int>(child.command) - 15)) ||
                (item.label == L"音乐样式" && shell::MemberMusicStyle(static_cast<int>(child.command) -
                    static_cast<int>(IceWidgetMenu::PanelStyleCommand) + 1)))
                options.back() += L"  VIP";
        }
        open_.Snap(1);
        slide_.Snap(0);
        hover_ = page_.focus = index;
        if (!Render()) return;
        const float end = width_ - Inset;
        const float cy = Top + Row * (index - page_.first + .5f);
        const float left = end - ChoiceWidth(item, selected >= 0);
        RECT anchor{rect_.left + std::lround(left * scale_), rect_.top + std::lround((cy - 12) * scale_),
            rect_.left + std::lround(end * scale_), rect_.top + std::lround((cy + 12) * scale_)};
        // The shared menu temporarily owns mouse capture. Its Escape/outside
        // dismissal returns here, leaving the widget's root panel available.
        choiceOpen_ = true;
        const int chosen = TrackChoiceMenu(hwnd_, anchor, options, selected, lang_);
        choiceOpen_ = false;
        if (done_ || !IsWindow(hwnd_) || !IsWindow(owner_)) return;
        SetCapture(hwnd_);
        if (GetCapture() != hwnd_) { Cancel(); return; }
        if (chosen >= 0 && chosen < static_cast<int>(item.children.size())) Finish(item.children[chosen].command);
        else Render();
    }
    void Choose(int i) {
        if (!Enabled(i) || closing_) return;
        if (page_.parent && i == 0) { ChangePage(true); return; }
        const auto& item = *Item(i);
        if (item.children.empty()) {
            if (item.color) { colorOwner = owner_; colorAnchor = at_; }
            Finish(item.command);
            return;
        }
        if (!page_.parent && Dropdown(item)) { OpenDropdown(i); return; }
        page_.focus = i;
        ChangePage(false);
    }
    void Key(WPARAM key) {
        if (closing_ || done_) return;
        if (panel_) {
            if (auto accepted = panel_->Key(hwnd_, key)) Finish(*accepted);
            else if (panel_->Dirty()) Render();
            return;
        }
        if (key == VK_ESCAPE || key == VK_LEFT || key == VK_BACK) {
            if (page_.parent) ChangePage(true);
            else if (key == VK_ESCAPE) Finish(0);
            else if (page_.focus >= RowCount()) Focus(-1);
        } else if (key == VK_SPACE || key == VK_RETURN) Choose(page_.focus);
        else if (key == VK_RIGHT) {
            const auto* item = Item(page_.focus);
            if (item && !item->children.empty()) Choose(page_.focus);
            else if (!page_.parent && page_.focus >= RowCount()) Focus(1);
        } else if (key == VK_UP || key == VK_DOWN || key == VK_TAB || key == VK_HOME || key == VK_END) {
            if (key == VK_HOME || key == VK_END) page_.focus = -1;
            Focus(key == VK_UP || key == VK_END || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? -1 : 1);
        }
    }
    void Focus(int step) {
        if (page_.focus < 0 && step < 0) page_.focus = 0;
        for (int i = 0; i < Count(); ++i) {
            page_.focus = (page_.focus + step + Count()) % Count();
            if (Enabled(page_.focus)) break;
        }
        Reveal();
        hover_ = -1;
        hint_ = !page_.parent && page_.focus >= RowCount();
        Render();
    }
    void Scroll(int delta) {
        if (panel_ || closing_) return;
        wheel_ += delta;
        const int maxFirst = page_.parent ? Count() - 1 - ChoiceCount() : RowCount() - visible_;
        page_.first = std::clamp(page_.first - wheel_ / WHEEL_DELTA * 2, 0, std::max(0, maxFirst));
        wheel_ %= WHEEL_DELTA;
        page_.focus = hover_ = pressed_ = -1;
        Render();
    }
    void Mouse(UINT message, float x, float y) {
        if (closing_) return;
        const auto anchor = glass_.TipPosition();
        x = anchor.x + (x - anchor.x) / paintedScale_;
        y = anchor.y + (y - anchor.y) / paintedScale_;
        if (panel_) {
            if (message == WM_LBUTTONDOWN && (x < Margin || x > width_-Margin || y < Margin || y > height_-Margin))
                Finish(0);
            else if (auto accepted = panel_->Mouse(hwnd_, message, x, y)) Finish(*accepted);
            else if (panel_->Dirty()) Render();
            return;
        }
        const int i = Hit(x, y);
        if (message == WM_LBUTTONDOWN) {
            if (x < Margin || x > width_ - Margin || y < Margin || y > height_ - Margin) { Finish(0); return; }
            pressed_ = i;
        } else if (message == WM_LBUTTONUP) {
            const int down = pressed_;
            pressed_ = -1;
            if (down == i && i >= 0) Choose(i);
        } else if (hover_ == i) return;
        if (hover_ != i || message != WM_MOUSEMOVE) {
            KillTimer(hwnd_, Hint);
            hint_ = false;
            if (!page_.parent && i >= RowCount() && message == WM_MOUSEMOVE)
                SetTimer(hwnd_, Hint, 480, nullptr);
        }
        hover_ = Hit(x, y);
        if (message == WM_MOUSEMOVE) page_.focus = -1;
        Render();
    }

    void Chevron(float x, float y, D2D1_COLOR_F ink) {
        canvas_.SetBrush(ink);
        canvas_.target->DrawLine({x-3.4f,y-1.5f},{x,y+1.8f},canvas_.brush.Get(),1.5f);
        canvas_.target->DrawLine({x-.45f,y+1.8f},{x+3.4f,y-1.5f},canvas_.brush.Get(),1.5f);
    }
    bool Hot(int i) const { return (hover_ >= 0 ? hover_ : page_.focus) == i; }
    void DrawRow(int i, float cy) {
        const auto& item = *Item(i);
        const float end = width_ - Inset;
        const auto ink = ColorF(item.role == Role::Delete ? 0xcd294e : 0x282530, item.enabled ? 1.f : .4f);
        if (Hot(i) && item.enabled)
            canvas_.FillRoundRect(Inset-7, cy-16, end+7, cy+16, 7, ColorF(0x241d39, pressed_ == i ? .11f : .055f));
        float limit = end;
        if (item.role == Role::Toggle) {
            canvas_.Toggle(end, cy, item.checked, !item.enabled, item.command);
            limit = end - 52;
        } else if (item.color) {
            const auto color = *item.color;
            canvas_.FillRoundRect(end-48, cy-10.5f, end, cy+10.5f, 5, ColorF(color));
            canvas_.DrawRoundRect(end-48, cy-10.5f, end, cy+10.5f, 5, ColorF(0x221834, .2f), .8f);
            const auto lum = 3 * (color >> 16) + 6 * ((color >> 8) & 255) + (color & 255);
            Chevron(end-11, cy, ColorF(lum > 1350 ? 0x17111d : 0xffffff, .8f));
            limit = end - 52;
        } else if (!item.children.empty()) {
            std::wstring value;
            for (const auto& child : item.children) {
                if (!child.checked) continue;
                if (!value.empty()) value += L" · ";
                value += Label(child, lang_);
            }
            const float w = ChoiceWidth(item, !value.empty());
            canvas_.FillRoundRect(end-w, cy-12, end, cy+12, 6, ColorF(0x20172b, .07f));
            if (!value.empty())
                canvas_.Text(value.c_str(), canvas_.centered.Get(), end-w+4, cy-13, end-19, cy+13, ink);
            Chevron(end - (value.empty() ? 15.5f : 12.f), cy, ink);
            limit = end-w-5;
        } else {
            canvas_.DrawChevron(end-5, cy, false, item.enabled, Palette{});
            limit -= 16;
        }
        canvas_.Text(Label(item, lang_).c_str(), canvas_.semibold.Get(), Inset, cy-15, limit, cy+15, ink);
    }
    void Scrollbar(int count, int visible, float top, float height) {
        if (count <= visible) return;
        const float length = std::max(13.f, visible * height / count);
        const float y = top + (height - length) * page_.first / (count - visible);
        canvas_.FillRoundRect(width_-30, y, width_-27, y+length, 1.5f, ColorF(0x20172b, .23f));
    }
    void DrawRoot() {
        for (int i = 0; i < visible_; ++i)
            DrawRow(i + page_.first, Top + Row * (i + .5f));
        Scrollbar(RowCount(), visible_, Top, Row * visible_);
        const auto y = height_ - 50;
        canvas_.FillRect(Inset-6, y-27, width_-Inset+6, y-26, ColorF(0x2b192d, .1f));
        for (int j = 0; j < toolCount_; ++j) {
            const auto& item = *tools_[j];
            const auto i = j + RowCount();
            const float x = Inset-5 + (j+.5f) * Step(), w = (Step() - 10) / 2;
            const bool selected = item.role == Role::Lock && item.checked;
            const auto tint = item.role == Role::Close ? 0xff3963 : selected ? 0x0068d9 : 0x26202e;
            const auto alpha = pressed_ == i ? .19f : Hot(i) ? .12f : .055f;
            canvas_.FillRoundRect(x-w, y-19, x+w, y+19, 9, ColorF(tint, selected ? alpha + .085f : alpha));
            Icon(canvas_, item.role, x, y, ColorF(tint, item.enabled ? 1.f : .3f));
            if (page_.focus == i)
                canvas_.DrawRoundRect(x-w, y-19, x+w, y+19, 9, ColorF(0x1479ef), 1.4f);
            if (Hot(i) && hint_) {
                const auto label = Label(item, lang_);
                const auto half = lang_ == "en" ? 65.f : 49.f;
                const auto center = std::clamp(x, Inset + half, width_ - Inset - half);
                canvas_.FillRoundRect(center-half, y-50, center+half, y-24, 7, ColorF(0x272432, .94f));
                canvas_.Text(label.c_str(), canvas_.noteCentered.Get(), center-half, y-50, center+half, y-24, ColorF(0xffffff));
            }
        }
    }
    void DrawChoices() {
        const auto end = width_ - Inset;
        const auto ink = ColorF(0x282530);
        if (Hot(0)) canvas_.FillRoundRect(Inset-6, Top, end+6, Top+Choice, 7, ColorF(0x20172b, .07f));
        canvas_.DrawChevron(Inset+5, Top+Choice/2, true, true, Palette{});
        canvas_.Text(Label(*page_.parent, lang_).c_str(), canvas_.semibold.Get(),
            Inset+22, Top, end, Top+Choice, ink);
        canvas_.FillRect(Inset, Top+Choice, end, Top+Choice+1, ColorF(0x241d39, .11f));
        for (int row = 1; row <= ChoiceCount() && row + page_.first < Count(); ++row) {
            const auto index = row + page_.first;
            const auto& item = *Item(index);
            const auto y = Top + Choice * (row + .5f);
            if (item.role == Role::Separator) {
                canvas_.FillRect(Inset, y, end, y+1, ColorF(0x20172b, .1f));
                continue;
            }
            if (Hot(index)) canvas_.FillRoundRect(Inset-6, y-14, end+6, y+14, 7, ColorF(0x20172b, .085f));
            if (item.checked) {
                canvas_.SetBrush(ColorF(0x006ce9));
                canvas_.target->DrawLine({Inset, y}, {Inset+4, y+4}, canvas_.brush.Get(), 1.8f);
                canvas_.target->DrawLine({Inset+3.5f, y+4}, {Inset+11, y-4}, canvas_.brush.Get(), 1.8f);
            }
            if (!item.children.empty()) canvas_.DrawChevron(end-4, y, false, true, Palette{});
            canvas_.Text(Label(item, lang_).c_str(), canvas_.semibold.Get(), Inset+22, y-14, end-14, y+14,
                item.enabled ? ink : ColorF(0x282530, .4f));
        }
        Scrollbar(Count()-1, ChoiceCount(), Top+Choice, Choice*ChoiceCount());
    }
    bool PaintContent(Clock::time_point now) {
        auto* target = canvas_.target.Get();
        target->BeginDraw();
        target->Clear(ColorF(0x000000u, 0.f));
        glass_.Paint(canvas_);
        target->SetTransform(D2D1::Matrix3x2F::Translation(slide_.Value(now), 0));
        bool painted = true;
        if (panel_) painted = panel_->Draw(canvas_, lang_);
        else if (page_.parent) DrawChoices();
        else DrawRoot();
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        return SUCCEEDED(target->EndDraw()) && painted;
    }

    // Rasterize text at the final DPI once, not at every intermediate size.
    // Invalidate on input, and drop the frame as soon as the motion settles.
    bool PaintFrame(Clock::time_point now, bool tick) {
        auto* target = canvas_.target.Get();
        paintedScale_ = 1;
        if (!tick || !open_.Active(now) || slide_.Active(now)) frame_.Reset();
        if (!frame_) {
            if (!PaintContent(now)) return false;
            if (!open_.Active(now)) return true;
            GdiFlush();
            const auto props = D2D1::BitmapProperties(target->GetPixelFormat(), float(dpi_), float(dpi_));
            if (FAILED(target->CreateBitmap(target->GetPixelSize(), surface_.Pixels(),
                    surface_.Width() * 4, props, &frame_))) return true;
        }
        paintedScale_ = .83f + .17f * open_.Value(now);
        target->BeginDraw();
        target->Clear(ColorF(0x000000u, 0.f));
        target->SetTransform(D2D1::Matrix3x2F::Scale(paintedScale_, paintedScale_, glass_.TipPosition()));
        target->DrawBitmap(frame_.Get());
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        return SUCCEEDED(target->EndDraw());
    }

    bool Render(bool tick = false) {
        if (done_ || !canvas_.target) return false;
        const auto now = Clock::now();
        if (closing_ && !open_.Active(now)) {
            done_ = true;
            ticker_.Pause();
            return true;
        }
        if (!PaintFrame(now, tick) ||
            !surface_.PresentFrame(hwnd_, nullptr, static_cast<BYTE>(std::lround(255 * open_.Value(now))))) {
            Cancel();
            return false;
        }
        if (open_.Active(now) || slide_.Active(now)) {
            ticker_.Run(hwnd_, [this] {
                Render(true);
                if (done_) ticker_.Pause();
            });
        } else {
            ticker_.Pause();
        }
        return true;
    }

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Popover*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Popover*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg) {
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
        case WM_KEYDOWN: self->Key(wp); return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE:
            self->Mouse(msg, GET_X_LPARAM(lp) / self->scale_, GET_Y_LPARAM(lp) / self->scale_);
            return 0;
        case WM_MOUSEWHEEL: self->Scroll(GET_WHEEL_DELTA_WPARAM(wp)); return 0;
        case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: self->Finish(0); return 0;
        case WM_TIMER:
            if (wp == Hint) { KillTimer(hwnd, Hint); self->hint_ = true; self->Render(); }
            return 0;
        case WM_SETTINGCHANGE:
            if (!Animate()) {
                self->animated_ = false;
                self->open_.Snap(self->open_.Target());
                self->slide_.Snap(0);
                self->Render();
            }
            return 0;
        case WM_ACTIVATEAPP: if (!wp) self->Cancel(); break;
        case WM_ACTIVATE: if (LOWORD(wp) == WA_INACTIVE) self->Cancel(); break;
        case WM_CAPTURECHANGED:
            if (!self->choiceOpen_ && reinterpret_cast<HWND>(lp) != hwnd) self->Cancel();
            break;
        case WM_SHOWWINDOW: if (!wp) self->Cancel(); break;
        case WM_CLOSE: case WM_CANCELMODE: case WM_DISPLAYCHANGE: case WM_DPICHANGED:
            self->Cancel(); return 0;
        case WM_DESTROY:
            self->ticker_.Stop();
            KillTimer(hwnd, Hint);
            self->done_ = true;
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND owner_{}, hwnd_{};
    POINT at_{};
    std::string lang_;
    WidgetColorPanel* panel_ = nullptr;
    std::vector<const Entry*> rows_;
    std::array<const Entry*, Tools.size()> tools_{};
    int toolCount_ = 0;
    std::vector<Page> history_;
    Page page_;
    SettingsCanvas canvas_;
    PopoverGlass glass_;
    platform::windows::LayeredSurface surface_;
    platform::windows::VBlankTicker ticker_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> frame_;
    float paintedScale_ = 1;
    RECT rect_{};
    MotionValue open_, slide_;
    UINT dpi_ = 96, result_ = 0;
    float scale_ = 1, width_ = 0, height_ = 0, tip_ = 0;
    int hover_ = -1, pressed_ = -1, wheel_ = 0, visible_ = 0;
    bool pointsToStart_ = true, horizontalEdge_ = false;
    bool animated_ = false, closing_ = false, done_ = false, hint_ = false;
    bool choiceOpen_ = false;
    platform::windows::ForegroundLease foreground_;
};
}

void InstallWidgetPopover(std::string_view selected, const SettingsCanvas* host) {
    if (active && language != selected) SendMessageW(active, WM_CANCELMODE, 0, 0);
    language = selected;
    hostCanvas = host;
    IceWidgetMenu::SetWidgetPresenter([](HWND owner, POINT at, const Items& items) {
        colorOwner = nullptr;
        return Popover(owner, at, items).Run();
    });
    IceWidgetColorPicker::SetPresenter([](HWND owner, IceWidgetColor& color, COLORREF defaults) -> std::optional<bool> {
        POINT at{};
        if (std::exchange(colorOwner, nullptr) == owner) {
            at = colorAnchor;
        } else if (!GetCursorPos(&at)) return {};
        WidgetColorPanel panel(color, defaults);
        const auto accepted = Popover(owner, at, panel).Run();
        if (!accepted) return {};
        if (*accepted) color = panel.Value();
        return *accepted != 0;
    });
}

void UninstallWidgetPopover() {
    hostCanvas = nullptr;
    IceWidgetMenu::SetWidgetPresenter(nullptr);
    IceWidgetColorPicker::SetPresenter(nullptr);
    colorOwner = nullptr;
    if (active) SendMessageW(active, WM_CANCELMODE, 0, 0);
}
}
