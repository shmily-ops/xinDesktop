#include "apps/settings-shell/settings_notice.h"
#include "apps/settings-shell/membership_badge.h"
#include "apps/settings-shell/settings_text.h"
#include "apps/settings-shell/wallpaper/preview_icons.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>

namespace lume::remake {
namespace {
using D2D1::ColorF;
using labels::Text;
constexpr int Width = 336, Height = 198, ButtonTop = 152, ButtonBottom = 182;
constexpr Text Quota{L"免费额度已用尽", L"免費額度已用盡", L"Free downloads used up"};
constexpr Text Feature{L"此功能为会员专属", L"此功能為會員專屬", L"Members only"};
constexpr Text SignInFeature{L"登录后可查看会员权益", L"登入後可查看會員權益", L"Sign in to see membership benefits"};
constexpr Text GotIt{L"知道了", L"知道了", L"Got it"};
constexpr Text SignInHint{L"登录可解锁更多额度", L"登入可解鎖更多額度", L"Sign in for more free downloads"};
constexpr Text MemberHint{L"开通会员解锁更多高级功能", L"開通會員解鎖更多進階功能", L"Join Lume to unlock advanced features"};
constexpr Text SkipLogin{L"暂不登录", L"暫不登入", L"Not now"};
constexpr Text Login{L"去登录", L"前往登入", L"Sign in"};
constexpr Text SkipMember{L"暂不开通", L"暫不開通", L"Not now"};
constexpr Text Join{L"开通会员", L"開通會員", L"Join Lume"};
constexpr Text Later{L"稍后再说", L"稍後再說", L"Later"};
constexpr Text ViewUpdate{L"查看更新", L"查看更新", L"View update"};
struct alignas(DWORD) Template {
    DLGTEMPLATE header{WS_POPUP | WS_SYSMENU, WS_EX_TOOLWINDOW, 0, 0, 0, 200, 120};
    WORD menu{}, windowClass{}, name{};
};

class Notice {
public:
    Notice(NoticeKind kind, const std::string& language, const std::wstring& version) : kind_(kind) {
        if (kind == NoticeKind::VipQuota) {
            title_ = labels::wall::VipQuota.For(language);
            actions_[1] = GotIt.For(language);
            return;
        }
        if (kind == NoticeKind::RemoveWallpaper) {
            title_ = labels::wall::ConfirmRemove.For(language);
            description_ = labels::wall::RemoveHint.For(language);
            actions_[0] = labels::wall::CancelRemove.For(language);
            actions_[1] = labels::wall::Remove.For(language);
            return;
        }
        const bool guest = kind == NoticeKind::GuestQuota || kind == NoticeKind::GuestFeature;
        const bool update = kind == NoticeKind::Update;
        const bool feature = kind == NoticeKind::MemberFeature || kind == NoticeKind::GuestFeature;
        title_ = (update ? labels::UpdateReminder : feature ? Feature : Quota).For(language);
        description_ = update ? L"Lume " + version + Text{L" 已可下载", L" 已可下載", L" is available"}.For(language) :
            (kind == NoticeKind::GuestFeature ? SignInFeature : guest ? SignInHint : MemberHint).For(language);
        actions_[0] = (update ? Later : guest ? SkipLogin : SkipMember).For(language);
        actions_[1] = (update ? ViewUpdate : guest ? Login : Join).For(language);
    }
    bool Run(HWND owner, const std::string& language, const RECT* anchor) {
        if (anchor) anchor_ = *anchor;
        else if (!GetWindowRect(owner,&anchor_)) return false;
        if (!canvas_.Initialize(language)) return false;
        Template dlg;
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &dlg.header, owner, Proc,
            reinterpret_cast<LPARAM>(this)) == IDOK;
    }
private:
    static constexpr UINT_PTR DotTimer = 1;
    int FirstAction() const { return actions_[0] ? 0 : 1; }
    int ButtonLeft(int index) const { return FirstAction() ? 96 : 18 + 155 * index; }
    int CompactBy() const { return description_.empty() ? 24 : 0; }

    void AnimateDots(bool visible) {
        if (kind_ != NoticeKind::VipQuota) return;
        BOOL enabled = TRUE;
        if (visible) SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        if (visible && enabled) {
            if (!animating_) animating_ = SetTimer(window_, DotTimer, 33, nullptr) != 0;
        } else if (animating_) {
            KillTimer(window_, DotTimer);
            animating_ = false;
            InvalidateRect(window_, nullptr, FALSE);
        }
    }

    static unsigned Scatter(unsigned value) {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ (value >> 16);
    }

    void Dots() {
        // Give every dot its own clock and quiet intervals. A pulse fits
        // inside its interval, so a change of timing cannot cause a flash.
        const auto now = animating_ ? GetTickCount64() : 1730ull;
        for (int row = -3; row <= 3; ++row) {
            for (int col = -3; col <= 3; ++col) {
                if (col * col + row * row > 10) continue;
                const unsigned seed = Scatter(static_cast<unsigned>((row+3)*7+col+4));
                const unsigned interval = 1560 + seed % 1400;
                const auto local = now + (seed >> 12) % interval;
                const unsigned event = Scatter(seed + static_cast<unsigned>(local / interval));
                const unsigned span = 720 + event % 610;
                const unsigned delay = (event >> 12) % (interval - span);
                const float t = (float(local % interval) - float(delay)) / float(span);
                const float wave = t > 0 && t < 1 ? std::sin(3.14159265f*t) : 0.f;
                const float pulse = wave * wave * (.70f + .10f * (event >> 30));
                const float x = 168.f + col * 6.65f;
                const float y = 48.f + row * 6.65f - 1.25f * pulse;
                const float radius = 1.85f + .68f * pulse;
                canvas_.FillEllipse(x,y,radius+1.65f,radius+1.65f,ColorF(0x9272F6,.13f*pulse));
                canvas_.FillEllipse(x,y,radius,radius,ColorF(0x7954DF,.25f+.75f*pulse));
            }
        }
    }

    void Icon() {
        auto& c = canvas_;
        const Palette p;
        if (kind_ == NoticeKind::VipQuota) {
            Dots();
            return;
        }
        if (kind_ == NoticeKind::RemoveWallpaper) {
            c.FillRoundRect(145,25,191,71,12,ColorF(0xEAF2FF));
            if (!trash_) {
                Microsoft::WRL::ComPtr<ID2D1Factory> factory;
                c.target->GetFactory(&factory);
                trash_ = preview::Shape(factory.Get(),preview::Icon::Trash);
            }
            if (trash_) {
                constexpr float scale = 23.f/512.f;
                c.target->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale) *
                    D2D1::Matrix3x2F::Translation(168-224*scale,48-248*scale));
                c.SetBrush(ColorF(0x3478F6));
                c.target->FillGeometry(trash_.Get(),c.brush.Get());
                c.target->SetTransform(D2D1::Matrix3x2F::Identity());
            }
            return;
        }
        const bool guest = kind_ == NoticeKind::GuestQuota;
        const bool update = kind_ == NoticeKind::Update;
        c.FillRoundRect(145,25,191,71,12,ColorF(guest ? 0x159B88 : update ? 0x3478F6 : 0x30343A));
        if (!guest && !update) {
            membership::Emblem(c,153,32,30);
            return;
        }
        const auto line = [&](float x, float y, float u, float v, float stroke) {
            c.SetBrush(p.white);
            c.target->DrawLine({x,y},{u,v},c.brush.Get(),stroke);
        };
        if (guest) {
            c.DrawRoundRect(154,36.5f,182,59.5f,4,p.white,2);
            c.FillEllipse(161.5f,43.5f,2.45f,2.45f,p.white);
            line(155,56,163,49,2); line(162,49,168.6f,53.5f,2);
            line(167.5f,53.5f,175,45,2); line(174,45,181,52,2);
            c.FillEllipse(185,65,11,11,p.white);
            c.FillEllipse(185,65,9.5f,9.5f,p.selected);
        }
        const float x = guest ? 185.f : 168.f, y = guest ? 65.f : 48.f, s = guest ? .44f : 1.f;
        line(x,y-13*s,x,y+4*s,3.2f*s);
        for (float sign : {-1.f,1.f}) {
            line(x+sign*8*s,y-3*s,x-sign*.75f*s,y+5.5f*s,3.2f*s);
            c.FillRoundRect(x+(sign*13-1.5f)*s,y+4*s,x+(sign*13+1.5f)*s,y+14*s,1.5f*s,p.white);
        }
        c.FillRoundRect(x-14.5f*s,y+11*s,x+14.5f*s,y+14*s,1.5f*s,p.white);
    }
    void Draw() {
        const Palette p;
        auto& c = canvas_;
        c.target->Clear(p.white);
        Icon();
        c.target->SetTransform(D2D1::Matrix3x2F::Scale(.9f,.9f,{168,98}));
        c.Text(title_,c.profileName.Get(),0,81,Width,115,p.text);
        c.target->SetTransform(D2D1::Matrix3x2F::Identity());
        if (!description_.empty())
            c.Text(description_.c_str(),c.centered.Get(),10,115,Width-10,137,ColorF(0x606065));
        const float top = float(ButtonTop - CompactBy()), bottom = float(ButtonBottom - CompactBy());
        for (int i=FirstAction(); i<2; ++i) {
            const float x = static_cast<float>(ButtonLeft(i));
            const bool pressed = (SendMessageW(button_[i],BM_GETSTATE,0,0) & BST_PUSHED) != 0;
            const auto fill = !i ? (pressed ? 0xD5D5DA : hover_==i ? 0xE4E4E8 : 0xEEEEF0) :
                (pressed ? 0x225BC0 : hover_==i ? 0x2868DC : 0x3478F6);
            c.FillRoundRect(x,top,x+145,bottom,9,ColorF(fill));
            c.Text(actions_[i],c.button.Get(),x,top,x+145,bottom,i ? p.white : p.text);
            if (GetFocus()==button_[i] && !(SendMessageW(window_,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS))
                c.DrawRoundRect(x+2,top+2,x+143,bottom-2,7,i ? p.white : p.selected,1.3f);
        }
    }
    bool Layout(UINT dpi) {
        const auto& parent=anchor_;
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromRect(&parent,MONITOR_DEFAULTTONEAREST),&monitor)) return false;
        const auto& work = monitor.rcWork;
        const int height = Height - CompactBy();
        dpi_ = std::min({dpi,static_cast<UINT>((work.right-work.left)*96/Width),
                         static_cast<UINT>((work.bottom-work.top)*96/height)});
        if (!dpi_) return false;
        const auto px = [this](int n) { return MulDiv(n,dpi_,96); };
        const int w=px(Width), h=px(height);
        const auto x = std::clamp((parent.left+parent.right-w)/2,work.left,work.right-w);
        const auto y = std::clamp((parent.top+parent.bottom-h)/2,work.top,work.bottom-h);
        // The icon geometry belongs to the factory that Reset releases.
        trash_.Reset();
        canvas_.Reset();
        SetWindowPos(window_,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        auto region=CreateRoundRectRgn(0,0,w+1,h+1,px(36),px(36));
        if (region && !SetWindowRgn(window_,region,FALSE)) DeleteObject(region);
        for (int i=FirstAction(); i<2; ++i) {
            const int left=ButtonLeft(i);
            const int top = px(ButtonTop - CompactBy());
            MoveWindow(button_[i],px(left),top,px(left+145)-px(left),px(ButtonBottom - CompactBy())-top,FALSE);
        }
        if (!surface_.EnsureSize(w,h) || FAILED(canvas_.EnsureRenderTarget(window_,dpi_,surface_.Dc()))) return false;
        RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        return true;
    }
    void Paint(HWND target, HDC dc) {
        if (!dc || !canvas_.target) return;
        canvas_.target->BeginDraw();
        Draw();
        if (FAILED(canvas_.target->EndDraw())) { EndDialog(window_,IDCANCEL); return; }
        RECT r{};
        GetClientRect(target,&r);
        MapWindowPoints(target,window_,reinterpret_cast<POINT*>(&r),2);
        BitBlt(dc,0,0,r.right-r.left,r.bottom-r.top,surface_.Dc(),r.left,r.top,SRCCOPY);
    }
    static LRESULT CALLBACK ButtonProc(HWND button,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
        auto& self = *reinterpret_cast<Notice*>(data);
        if (message==WM_MOUSEMOVE && self.hover_!=static_cast<int>(id)) {
            self.hover_=static_cast<int>(id);
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,button,0};
            TrackMouseEvent(&track);
            InvalidateRect(button,nullptr,FALSE);
        } else if (message==WM_MOUSELEAVE) {
            if (self.hover_==static_cast<int>(id)) self.hover_=-1;
            InvalidateRect(button,nullptr,FALSE);
        } else if (message==WM_NCDESTROY) RemoveWindowSubclass(button,ButtonProc,id);
        return DefSubclassProc(button,message,w,l);
    }
    static INT_PTR CALLBACK Proc(HWND window,UINT message,WPARAM w,LPARAM l) {
        if (message==WM_INITDIALOG) {
            auto& self=*reinterpret_cast<Notice*>(l);
            SetWindowLongPtrW(window,DWLP_USER,l);
            self.window_=window;
            if (self.description_.empty()) SetWindowTextW(window, self.title_);
            else SetWindowTextW(window,(std::wstring(self.title_)+L"  "+self.description_).c_str());
            for (int i=self.FirstAction(); i<2; ++i) {
                const INT_PTR id=i ? IDOK : IDCANCEL;
                self.button_[i]=CreateWindowExW(0,L"BUTTON",self.actions_[i],
                    WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,window,
                    reinterpret_cast<HMENU>(id),GetModuleHandleW(nullptr),nullptr);
                if (!self.button_[i]) { EndDialog(window,IDCANCEL); return TRUE; }
                SetWindowSubclass(self.button_[i],ButtonProc,i,reinterpret_cast<DWORD_PTR>(&self));
            }
            if (!self.Layout(GetDpiForWindow(window))) { EndDialog(window,IDCANCEL); return TRUE; }
            const bool removing = self.kind_ == NoticeKind::RemoveWallpaper;
            if (removing) SendMessageW(window,DM_SETDEFID,IDCANCEL,0);
            SetFocus(self.button_[removing ? 0 : 1]);
            return FALSE;
        }
        auto* self=reinterpret_cast<Notice*>(GetWindowLongPtrW(window,DWLP_USER));
        if (!self) return FALSE;
        switch(message) {
        case WM_SHOWWINDOW:
            self->AnimateDots(w != FALSE);
            break;
        case WM_SETTINGCHANGE:
            self->AnimateDots(IsWindowVisible(window) != FALSE);
            break;
        case WM_TIMER:
            if (w == DotTimer && self->animating_) {
                const auto px = [self](int n) { return MulDiv(n,self->dpi_,96); };
                const RECT dots{px(141),px(20),px(195),px(75)};
                InvalidateRect(window, &dots, FALSE);
                return TRUE;
            }
            break;
        case WM_DESTROY:
            self->AnimateDots(false);
            break;
        case WM_DPICHANGED:
            if (!self->Layout(HIWORD(w))) EndDialog(window,IDCANCEL);
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(w)==IDOK || LOWORD(w)==IDCANCEL) {
                EndDialog(window,LOWORD(w));
                return TRUE;
            }
            break;
        case WM_CLOSE: EndDialog(window,IDCANCEL); return TRUE;
        case WM_ERASEBKGND: return TRUE;
        case WM_DRAWITEM: {
            const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
            self->Paint(item.hwndItem,item.hDC);
            return TRUE;
        }
        case WM_PRINTCLIENT: self->Paint(window,reinterpret_cast<HDC>(w)); return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            const auto dc=BeginPaint(window,&ps);
            self->Paint(window,dc);
            EndPaint(window,&ps);
            return TRUE;
        }
        }
        return FALSE;
    }

    NoticeKind kind_;
    const wchar_t* title_{};
    const wchar_t* actions_[2]{};
    std::wstring description_;
    HWND window_{},button_[2]{};
    RECT anchor_{};
    UINT dpi_=96;
    int hover_=-1;
    bool animating_ = false;
    platform::windows::LayeredSurface surface_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> trash_;
    SettingsCanvas canvas_;
};
}

bool ShowSettingsNotice(HWND owner,const std::string& language,NoticeKind kind,const std::wstring& version,
                        const RECT* anchor) {
    if (!IsWindow(owner) || !IsWindowEnabled(owner)) return false;
    return Notice(kind,language,version).Run(owner,language,anchor);
}
}
