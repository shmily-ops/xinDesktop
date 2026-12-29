#include "apps/settings-shell/membership_dialog.h"
#include "apps/settings-shell/membership_badge.h"
#include "apps/settings-shell/settings_text.h"
#include "vendor/qrcodegen/qrcodegen.hpp"
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <utility>

namespace lume::remake {
namespace {
constexpr int PlanBase = 100, Order = 110;
constexpr UINT_PTR SelectionTimer = 0x4D56;
constexpr UINT_PTR CheckoutTimer = 0x4D57;
constexpr UINT CheckoutDelay = 190;
constexpr int Width = 680, Height = 464;
constexpr int PlanTop = 84, PlanWidth = 124, PlanBottom = 201;
constexpr int PlanLeft(int slot) { return 24 + 135 * slot; }
constexpr int AccountLeft = 92, AccountRight = 416;
constexpr float BadgeScale = .84f;
constexpr int CloseX = 26, CloseY = 24, CloseHalf = 16;
constexpr std::array Plans{"monthly", "yearly", "lifetime"};
constexpr std::array VisualOrder{0, 1, 2};
constexpr std::array Prices{L"2", L"8", L"15"};
constexpr std::array<labels::Text, 3> PlanNames{{
    {L"月卡", L"月卡", L"Monthly"},
    {L"年卡", L"年卡", L"Yearly"},
    {L"永久会员", L"永久會員", L"Lifetime"}
}};
constexpr std::array<labels::Text, 3> PlanTerms{{
    {L"30 天", L"30 天", L"30 days"},
    {L"365 天", L"365 天", L"365 days"},
    {L"永久有效", L"永久有效", L"Never expires"}
}};
constexpr labels::Text Title{L"Lume 会员", L"Lume 會員", L"Lume membership"};
constexpr labels::Text Pay{L"生成支付二维码", L"產生付款 QR 碼", L"Generate payment QR"};
constexpr labels::Text SwitchPlan{L"切换套餐并生成新码", L"切換方案並產生新碼", L"Switch plan and generate QR"};
constexpr labels::Text Regenerate{L"重新生成二维码", L"重新產生 QR 碼", L"Generate QR again"};
constexpr labels::Text ReplaceCode{
    L"正在切换套餐，请勿使用原二维码。", L"正在切換方案，請勿使用原 QR 碼。",
    L"Switching plans. Do not use the previous code."};
constexpr labels::Text Unpaid{
    L"已有未付订单，可重新生成二维码。", L"已有未付訂單，可重新產生 QR 碼。",
    L"Unpaid order found. Generate a new code."};
constexpr labels::Text UnpaidError{
    L"未付订单暂时无法更新，请稍后重试。", L"未付訂單暫時無法更新，請稍後重試。",
    L"Could not update the unpaid order. Try again."};
constexpr labels::Text Retry{L"重新查询付款结果", L"重新查詢付款結果", L"Check payment again"};
constexpr labels::Text Close{L"关闭", L"關閉", L"Close"};
constexpr labels::Text Active{L"会员已开通", L"會員已開通", L"Membership active"};
constexpr labels::Text FreeHeading{L"免费", L"免費", L"Free"};
constexpr labels::Text MemberHeading{L"会员", L"會員", L"Member"};
constexpr labels::Text CoreFeatures{L"基础功能", L"基本功能", L"Core features"};
constexpr labels::Text FeaturedWallpapers{L"精选壁纸", L"精選桌布", L"Featured wallpapers"};
constexpr std::array<labels::Text, 4> FreeFeatures{{
    CoreFeatures,
    FeaturedWallpapers,
    {L"免费组件", L"免費元件", L"Free widgets"},
    {L"多屏支持", L"多螢幕支援", L"Multi-monitor support"}
}};
constexpr std::array<labels::Text, 6> MemberFeatures{{
    CoreFeatures,
    FeaturedWallpapers,
    {L"高级设置", L"進階設定", L"Advanced settings"},
    {L"更多组件", L"更多元件", L"More widgets"},
    {L"极速下载", L"極速下載", L"High-speed downloads"},
    {L"技术支持", L"技術支援", L"Technical support"}
}};
constexpr int FreeList = 120, MemberList = 121;
constexpr int FreeX = 44, MemberX = 241, ListTop = 216, ListWidth = 157;
constexpr labels::Text Wechat{L"微信扫码支付", L"微信掃碼付款", L"WeChat Pay"};
constexpr labels::Text Ready{
    L"选择套餐后自动生成微信付款码。", L"選擇方案後自動產生微信付款碼。",
    L"Select a plan to generate a WeChat payment code."};
constexpr labels::Text Creating{L"正在生成二维码…", L"正在產生 QR 碼…", L"Generating QR code…"};
constexpr labels::Text Waiting{L"等待扫码付款", L"等待掃碼付款", L"Awaiting payment"};
constexpr labels::Text Retrying{
    L"正在重新查询，已付款请勿重复支付。", L"正在重新查詢，已付款請勿重複支付。",
    L"Checking again. Please do not pay twice."};
constexpr labels::Text Verifying{
    L"正在核实付款，请勿重复支付。", L"正在核實付款，請勿重複付款。",
    L"Verifying payment. Please do not pay again."};
constexpr labels::Text Paid{L"付款已确认，会员已开通", L"付款已確認，會員已開通", L"Payment confirmed. Membership active."};
constexpr labels::Text Success{L"支付成功", L"付款成功", L"Payment successful"};
constexpr labels::Text Syncing{
    L"付款已确认，正在更新会员状态。", L"付款已確認，正在更新會員狀態。",
    L"Payment confirmed. Updating your membership."};
constexpr labels::Text AlreadyLifetime{
    L"当前账号已开通永久会员", L"目前帳號已開通永久會員",
    L"This account has lifetime membership"};
constexpr labels::Text Expired{
    L"订单已关闭或过期，可以重新生成二维码。", L"訂單已關閉或過期，可以重新產生 QR 碼。",
    L"Order closed or expired. Generate a new code."};
constexpr labels::Text Failed{
    L"暂时无法使用支付，请稍后重试。", L"暫時無法使用付款，請稍後重試。",
    L"Payment is unavailable. Please try again later."};
constexpr labels::Text QrFailed{
    L"无法显示二维码，已付款请勿重复支付。", L"無法顯示 QR 碼，已付款請勿重複支付。",
    L"Could not show the code. Please do not pay twice."};

struct alignas(DWORD) DialogTemplate {
    DLGTEMPLATE header{WS_POPUP | WS_SYSMENU | DS_CENTER | DS_MODALFRAME, 0, 0, 0, 0, 400, 240};
    WORD menu = 0, windowClass = 0, name = 0;
};

D2D1_COLOR_F Color(UINT32 hex) { return D2D1::ColorF(hex); }
D2D1_COLOR_F Mix(D2D1_COLOR_F from, D2D1_COLOR_F to, float value) {
    return D2D1::ColorF(from.r + (to.r - from.r) * value,
        from.g + (to.g - from.g) * value, from.b + (to.b - from.b) * value);
}

void DrawWeChat(SettingsCanvas& c, float x, float y) {
    const auto green = Color(0x10B85A), white = Color(0xFFFFFF);
    c.FillRoundRect(x, y, x+20, y+20, 5, green);
    c.FillEllipse(x+8.2f, y+8.3f, 6, 4.8f, white);
    c.FillEllipse(x+6.3f, y+7.3f, .8f, .8f, green);
    c.FillEllipse(x+10.4f, y+7.3f, .8f, .8f, green);
    c.FillEllipse(x+13, y+12.7f, 5.7f, 4.6f, green);
    c.FillEllipse(x+13, y+12.7f, 5, 4, white);
    c.FillEllipse(x+11.4f, y+11.9f, .65f, .65f, green);
    c.FillEllipse(x+14.8f, y+11.9f, .65f, .65f, green);
}

void Check(SettingsCanvas& canvas, float x, float y, float size, D2D1_COLOR_F color, float stroke = 2.f) {
    canvas.SetBrush(color);
    canvas.target->DrawLine(D2D1::Point2F(x, y + size * .5f),
        D2D1::Point2F(x + size * .36f, y + size * .85f), canvas.brush.Get(), stroke);
    canvas.target->DrawLine(D2D1::Point2F(x + size * .36f, y + size * .85f),
        D2D1::Point2F(x + size, y + size * .08f), canvas.brush.Get(), stroke);
}

void DrawQr(SettingsCanvas& canvas, RECT bounds, UINT dpi, int size,
            const std::vector<unsigned char>& modules) {
    const auto step = std::min(bounds.right - bounds.left, bounds.bottom - bounds.top) / (size + 8);
    if (step < 1) return;
    const auto edge = step * (size + 8);
    const auto left = (bounds.left + bounds.right - edge) / 2;
    const auto top = (bounds.top + bounds.bottom - edge) / 2;
    const float scale = 96.f / static_cast<float>(dpi);
    const auto antialias = canvas.target->GetAntialiasMode();
    canvas.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    canvas.FillRect(left * scale, top * scale, (left + edge) * scale, (top + edge) * scale, Color(0xFFFFFF));
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (!modules[static_cast<std::size_t>(y * size + x)]) continue;
            const auto x0 = left + (x + 4) * step, y0 = top + (y + 4) * step;
            canvas.FillRect(x0 * scale, y0 * scale, (x0 + step) * scale, (y0 + step) * scale, Color(0x000000));
        }
    }
    canvas.target->SetAntialiasMode(antialias);
}
}

void MembershipDialog::Show(HWND owner, HINSTANCE instance, std::string language,
                            std::wstring account, bool lifetime, Send send, bool memberActive, std::wstring expiresAt) {
    if (window_) return;
    instance_ = instance;
    language_ = std::move(language);
    account_ = std::move(account);
    send_ = std::move(send);
    lifetime_ = lifetime;
    // A receipt can outlive the membership. Only the current account profile
    // grants the badge and expiry.
    memberActive_ = memberActive || lifetime;
    expiresAt_ = std::move(expiresAt);
    showPaid_ = memberActive_ && state_ == "paid" && error_.empty() && !paidDismissed_;
    paidDismissed_ = false;
    DialogTemplate dialog;
    DialogBoxIndirectParamW(instance, &dialog.header, owner, WindowProc, reinterpret_cast<LPARAM>(this));
    if (state_ == "paid" && error_.empty()) paidDismissed_ = true;
    send_ = {};
    account_.clear();
}

void MembershipDialog::SetMembership(bool active, std::wstring expiresAt) {
    memberActive_ = active;
    expiresAt_ = active ? std::move(expiresAt) : std::wstring{};
    lifetime_ = active && expiresAt_.empty();
    if (!active) showPaid_ = false;
    if (window_) {
        LayoutAccount();
        Render();
    }
}

void MembershipDialog::Reset() {
    CancelCheckout(true);
    if (window_) EndDialog(window_, IDCANCEL);
    state_ = "idle";
    plan_.clear();
    error_.clear();
    code_.clear();
    modules_.clear();
    size_ = 0;
    selected_ = 0;
    memberActive_ = false;
    lifetime_ = false;
    expiresAt_.clear();
    showPaid_ = paidDismissed_ = false;
}

void MembershipDialog::Update(const nlohmann::json& snapshot) {
    const auto previous = state_;
    const bool wasSyncing = previous == "paid" && !error_.empty();
    state_ = snapshot.value("status", "idle");
    plan_ = snapshot.value("planId", "");
    error_ = snapshot.value("error", "");
    if (state_ != "paid") showPaid_ = paidDismissed_ = false;
    else if (window_ && (previous != "paid" || wasSyncing)) showPaid_ = memberActive_;
    if (checkoutDue_) {
        // Only an actual selection can schedule a replacement. A slow create
        // must settle before that intent can run, and a receipt always wins.
        if (state_ == "pending" && !SelectedPendingOrder()) {
            if (previous == "creating") ArmCheckout();
        } else if (state_ == "creating" && plan_ != Plans[selected_]) {
            KillTimer(window_, CheckoutTimer);
        } else if (state_ != "conflict" || previous != "conflict") {
            CancelCheckout();
        }
    }
    const auto code = state_ == "pending" ? snapshot.value("codeUrl", "") : std::string{};
    if (code != code_) {
        code_ = code;
        size_ = 0;
        modules_.clear();
        if (!code_.empty() && code_.size() <= 2048 && code_.find('\0') == std::string::npos) {
            try {
                const auto qr = qrcodegen::QrCode::encodeText(code_.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
                size_ = qr.getSize();
                modules_.resize(static_cast<std::size_t>(size_ * size_));
                for (int y = 0; y < size_; ++y)
                    for (int x = 0; x < size_; ++x)
                        modules_[static_cast<std::size_t>(y * size_ + x)] = qr.getModule(x, y);
            } catch (...) {
                size_ = 0;
                modules_.clear();
            }
        }
    }
    Render();
    if (window_ && previous == "creating" && GetFocus() == closeButton_ &&
        IsWindowEnabled(planButtons_[selected_])) SetFocus(planButtons_[selected_]);
}

INT_PTR CALLBACK MembershipDialog::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MembershipDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        self = reinterpret_cast<MembershipDialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
    }
    return self ? self->Handle(hwnd, message, wParam, lParam) : FALSE;
}

LRESULT CALLBACK MembershipDialog::ControlProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                                               UINT_PTR, DWORD_PTR data) {
    auto* self = reinterpret_cast<MembershipDialog*>(data);
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        self->DrawControl(hwnd, dc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        self->DrawControl(hwnd, reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_MOUSEMOVE: {
        const auto id = GetDlgCtrlID(hwnd);
        if (self->hover_ != id) {
            const bool animateClose = id == IDCANCEL || self->hover_ == IDCANCEL;
            self->hover_ = id;
            if (animateClose) self->AnimateSelection();
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tracking);
            self->Invalidate();
        }
        break;
    }
    case WM_MOUSELEAVE:
        if (self->hover_ == GetDlgCtrlID(hwnd)) {
            self->hover_ = -1;
            if (hwnd == self->closeButton_) self->AnimateSelection();
            self->Invalidate();
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_UPDATEUISTATE:
    case BM_SETCHECK: {
        const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
        self->Invalidate();
        return result;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, ControlProc, 1);
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

INT_PTR MembershipDialog::Handle(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_INITDIALOG: {
        window_ = hwnd;
        hover_ = -1;
        SetWindowTextW(hwnd, Title.For(language_));
        if (!canvas_.Initialize(language_)) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        BOOL animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        animationsEnabled_ = animate != FALSE;
        const DWORD corners = 2;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        const auto make = [&](const wchar_t* type, const wchar_t* text, DWORD style, int id) {
            const auto control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
            SetWindowSubclass(control, ControlProc, 1, reinterpret_cast<DWORD_PTR>(this));
            return control;
        };
        heading_ = make(L"STATIC", account_.c_str(), SS_LEFT, -1);
        accountLabel_ = make(L"STATIC", L"", SS_LEFT, -1);
        // Expose the painted lists to screen readers without adding tab stops.
        const auto makeList = [&](int id, labels::Text heading, const auto& features) {
            std::wstring description = heading.For(language_);
            for (const auto& feature : features) {
                description += L"\r\n";
                description += feature.For(language_);
            }
            make(L"STATIC", description.c_str(), SS_LEFT, id);
        };
        makeList(FreeList, FreeHeading, FreeFeatures);
        makeList(MemberList, MemberHeading, MemberFeatures);
        for (const auto index : VisualOrder) {
            const auto accessible = std::wstring(PlanNames[index].For(language_)) + L"  ¥" + Prices[index] +
                L"  " + PlanTerms[index].For(language_);
            planButtons_[index] = make(L"BUTTON", accessible.c_str(),
                BS_AUTORADIOBUTTON | (index == 0 ? WS_GROUP : 0) | WS_TABSTOP, PlanBase + index);
        }
        orderButton_ = make(L"BUTTON", Pay.For(language_), BS_DEFPUSHBUTTON | WS_GROUP | WS_TABSTOP, Order);
        SendMessageW(hwnd, DM_SETDEFID, Order, 0);
        closeButton_ = make(L"BUTTON", Close.For(language_), BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL);
        statusLabel_ = make(L"STATIC", L"", SS_CENTER, -1);
        selected_ = 0;
        for (int i = 0; i < static_cast<int>(Plans.size()); ++i)
            if (plan_ == Plans[i]) selected_ = i;
        CheckRadioButton(hwnd, PlanBase, PlanBase + 2, PlanBase + selected_);
        AnimateSelection(true);
        Layout(GetDpiForWindow(hwnd));
        if (state_ == "idle" && !lifetime_) QueueCheckout();
        Render();
        const auto initialFocus = IsWindowEnabled(planButtons_[selected_]) ? planButtons_[selected_] :
            IsWindowEnabled(orderButton_) ? orderButton_ : closeButton_;
        SetFocus(initialFocus);
        return FALSE;
    }
    case WM_DPICHANGED:
        if (const auto* suggested = reinterpret_cast<RECT*>(lParam))
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0, SWP_NOZORDER | SWP_NOSIZE);
        Layout(HIWORD(wParam));
        Render();
        return TRUE;
    case WM_SETTINGCHANGE: {
        BOOL animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        animationsEnabled_ = animate != FALSE;
        if (!animationsEnabled_) AnimateSelection(true);
        return TRUE;
    }
    case WM_NCHITTEST: {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        ScreenToClient(hwnd, &point);
        RECT close{};
        GetWindowRect(closeButton_, &close);
        MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&close), 2);
        if (!PtInRect(&close, point) && point.y >= 0 && point.y < MulDiv(PlanTop, layoutDpi_, 96) &&
            point.x >= 0 && point.x < MulDiv(Width, layoutDpi_, 96)) {
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, HTCAPTION);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND: {
        const auto id = LOWORD(wParam);
        if (id == IDCANCEL) { CancelCheckout(true); EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (id >= PlanBase && id < PlanBase + 3 && HIWORD(wParam) == BN_CLICKED) {
            if (IsWindowEnabled(planButtons_[id - PlanBase])) {
                selected_ = id - PlanBase;
                QueueCheckout();
                Render();
                UpdateWindow(hwnd);
            }
            return TRUE;
        }
        if (id == Order && HIWORD(wParam) == BN_CLICKED && IsWindowEnabled(orderButton_) && send_) {
            if (SelectedPendingOrder() || state_ == "verifying" || (state_ == "paid" && !error_.empty())) {
                if (!error_.empty()) send_({ui::AccountAction::MembershipRetry, {}});
            } else if (state_ != "creating" && !lifetime_) {
                showPaid_ = false;
                send_({ui::AccountAction::MembershipCheckout, Plans[selected_]});
            }
            return TRUE;
        }
        break;
    }
    case WM_TIMER:
        if (wParam == CheckoutTimer) {
            KillTimer(hwnd, CheckoutTimer);
            if (!checkoutDue_ || state_ == "creating") return TRUE;
            if (GetTickCount64() < checkoutDue_) { ArmCheckout(); return TRUE; }
            checkoutDue_ = 0;
            if (IsWindowVisible(hwnd) && IsWindowEnabled(planButtons_[selected_]) &&
                !SelectedPendingOrder() && send_) {
                send_({ui::AccountAction::MembershipCheckout, Plans[selected_]});
            }
            if (window_) Render();
            return TRUE;
        }
        if (wParam == SelectionTimer) {
            const auto now = MotionValue::Clock::now();
            bool active = closeHover_.Active(now);
            for (const auto& value : selection_) active = active || value.Active(now);
            Invalidate();
            if (!active) KillTimer(hwnd, SelectionTimer);
            return TRUE;
        }
        break;
    case WM_SHOWWINDOW:
        if (!wParam) { CancelCheckout(true); KillTimer(hwnd, SelectionTimer); }
        break;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: Paint(); return TRUE;
    case WM_PRINTCLIENT: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        if (DrawSurface(dc)) BitBlt(dc, 0, 0, surfaceSize_.cx, surfaceSize_.cy, surface_, 0, 0, SRCCOPY);
        return TRUE;
    }
    case WM_CLOSE: CancelCheckout(true); EndDialog(hwnd, IDCANCEL); return TRUE;
    case WM_NCDESTROY:
        CancelCheckout();
        KillTimer(hwnd, SelectionTimer);
        ReleaseSurface();
        canvas_ = SettingsCanvas{};
        if (font_) { DeleteObject(font_); font_ = nullptr; }
        SetWindowLongPtrW(hwnd, DWLP_USER, 0);
        window_ = nullptr;
        break;
    }
    return FALSE;
}

void MembershipDialog::AnimateSelection(bool snap) {
    const auto now = MotionValue::Clock::now();
    const float close = hover_ == IDCANCEL ? 1.f : 0.f;
    if (snap || !animationsEnabled_) closeHover_.Snap(close);
    else closeHover_.Retarget(close, now, MotionValue::Duration(90));
    bool active = closeHover_.Active(now);
    const int plan = DisplayedPlan();
    for (int i = 0; i < 3; ++i) {
        if (snap || !animationsEnabled_) selection_[i].Snap(i == plan ? 1.f : 0.f);
        else selection_[i].Retarget(i == plan ? 1.f : 0.f, now, MotionValue::Duration(150));
        active = active || selection_[i].Active(now);
    }
    if (window_) {
        if (active && !snap && animationsEnabled_) SetTimer(window_, SelectionTimer, 16, nullptr);
        else KillTimer(window_, SelectionTimer);
    }
}

void MembershipDialog::Layout(UINT dpi) {
    if (!dpi) dpi = 96;
    RECT frame{};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE)), FALSE,
        static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_EXSTYLE)), dpi);
    const auto chromeWidth = frame.right - frame.left, chromeHeight = frame.bottom - frame.top;
    MONITORINFO monitor{sizeof(monitor)};
    const bool workArea = GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE;
    int fitDpi = static_cast<int>(dpi);
    if (workArea) {
        const auto& r = monitor.rcWork;
        fitDpi = std::min({fitDpi,
            static_cast<int>((r.right - r.left - chromeWidth - 16) * 96 / Width),
            static_cast<int>((r.bottom - r.top - chromeHeight - 16) * 96 / Height)});
    }
    layoutDpi_ = static_cast<UINT>(std::max(48, fitDpi));
    const auto px = [&](int x) { return MulDiv(x, layoutDpi_, 96); };
    const auto set = [&](HWND child, int x, int y, int w, int h) {
        MoveWindow(child, px(x), px(y), px(x+w) - px(x), px(y+h) - px(y), FALSE);
    };
    RECT bounds{};
    GetWindowRect(window_, &bounds);
    if (!IsWindowVisible(window_))
        if (const auto owner = GetWindow(window_, GW_OWNER)) GetWindowRect(owner, &bounds);
    const auto width = px(Width) + chromeWidth, height = px(Height) + chromeHeight;
    auto left = (bounds.left + bounds.right - width) / 2, top = (bounds.top + bounds.bottom - height) / 2;
    if (workArea) {
        const auto& r = monitor.rcWork;
        left = std::clamp(left, r.left, std::max(r.left, r.right - width));
        top = std::clamp(top, r.top, std::max(r.top, r.bottom - height));
    }
    ReleaseSurface();
    SetWindowPos(window_, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    LayoutAccount();
    set(GetDlgItem(window_, FreeList), FreeX, ListTop, ListWidth, 216);
    for (int slot = 0; slot < 3; ++slot)
        set(planButtons_[VisualOrder[slot]], PlanLeft(slot), PlanTop, PlanWidth, PlanBottom - PlanTop);
    set(closeButton_, CloseX - CloseHalf, CloseY - CloseHalf, 2 * CloseHalf, 2 * CloseHalf);
    set(orderButton_, 449, 389, 192, 36);
    qrRect_ = {px(453), px(151), px(637), px(335)};
    if (font_) DeleteObject(font_);
    font_ = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    for (const auto child : {heading_, accountLabel_, statusLabel_, planButtons_[0],
        planButtons_[1], planButtons_[2], orderButton_, closeButton_})
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    Invalidate();
}

void MembershipDialog::LayoutAccount() {
    const auto px = [&](int x) { return MulDiv(x, layoutDpi_, 96); };
    const int left = px(AccountLeft), width = px(AccountRight) - left;
    MoveWindow(heading_, left, px(22), width, px(42)-px(22), FALSE);
    MoveWindow(accountLabel_, left, px(43), width, px(63)-px(43), FALSE);
    MoveWindow(GetDlgItem(window_, MemberList), px(MemberX), px(ListTop), px(MemberX+ListWidth)-px(MemberX),
        px(432)-px(ListTop), FALSE);
}

bool MembershipDialog::SelectedPendingOrder() const {
    // The session keeps polling the original order while the user browses.
    // Only the corresponding card may show that QR or retry its status.
    return state_ == "pending" && plan_ == Plans[selected_];
}

bool MembershipDialog::CanDisplayCode() const {
    return SelectedPendingOrder() && !lifetime_ && size_ > 0 &&
        std::min(qrRect_.right - qrRect_.left, qrRect_.bottom - qrRect_.top) >= size_ + 8;
}

int MembershipDialog::DisplayedPlan() const {
    // Do not advertise an older unpaid order as the user's lifetime plan.
    // Keep its selection intact in case the profile is refreshed again.
    return lifetime_ && !showPaid_ && state_ != "verifying" ? 2 : selected_;
}

void MembershipDialog::CancelCheckout(bool withdrawSwitch) {
    if (window_) KillTimer(window_, CheckoutTimer);
    checkoutDue_ = 0;
    // A "creating" snapshot can represent an intent awaiting an older poll.
    // Withdraw it before the next message can dispatch it. An already
    // submitted order is owned by the session and cannot be cancelled here.
    if (withdrawSwitch && window_ && state_ == "creating" && send_)
        send_({ui::AccountAction::MembershipCancelSwitch, {}});
}

void MembershipDialog::ArmCheckout() {
    const auto now = GetTickCount64();
    const auto remaining = checkoutDue_ > now ? static_cast<UINT>(checkoutDue_ - now) : 1u;
    if (!SetTimer(window_, CheckoutTimer, remaining, nullptr)) checkoutDue_ = 0;
}

void MembershipDialog::QueueCheckout() {
    CancelCheckout(plan_ != Plans[selected_]);
    if (!send_ || lifetime_ || SelectedPendingOrder() ||
        (state_ == "creating" && plan_ == Plans[selected_])) return;
    checkoutDue_ = GetTickCount64() + CheckoutDelay;
    if (state_ != "creating") ArmCheckout();
}

void MembershipDialog::Render() {
    if (!window_) return;
    const auto focus = GetFocus();
    const bool childFocused = focus && GetParent(focus) == window_;
    const bool creating = state_ == "creating" || checkoutDue_ != 0;
    const bool conflict = state_ == "conflict", verifying = state_ == "verifying";
    const bool syncing = state_ == "paid" && !error_.empty();
    const bool locked = verifying || syncing || showPaid_ || lifetime_;
    for (int i = 0; i < 3; ++i) {
        EnableWindow(planButtons_[i], !locked);
        if (locked && plan_ == Plans[i]) selected_ = i;
    }
    const bool waiting = SelectedPendingOrder();
    const bool switching = (state_ == "pending" || conflict) && plan_ != Plans[selected_];
    const bool retry = syncing || ((waiting || verifying) && !error_.empty());
    CheckRadioButton(window_, PlanBase, PlanBase + 2, PlanBase + DisplayedPlan());
    AnimateSelection();
    const auto& message = verifying ? Verifying : creating ? (switching ? ReplaceCode : Creating) : syncing ? Syncing :
        showPaid_ ? Paid : lifetime_ ? AlreadyLifetime :
        conflict ? (error_.empty() ? Unpaid : UnpaidError) : waiting ?
        (!CanDisplayCode() ? QrFailed : error_.empty() ? Wechat : Retrying) :
        state_ == "canceled" || state_ == "timeout" ? Expired :
        state_ == "error" || !error_.empty() ? Failed : Ready;
    const bool enabled = (!locked && !waiting && !creating) || retry;
    const bool showAction = enabled || CanDisplayCode();
    const auto& action = retry ? Retry : switching ? SwitchPlan :
        conflict || state_ == "error" || state_ == "timeout" || state_ == "canceled" ?
        Regenerate : waiting ? Waiting : Pay;
    const auto px = [&](int x) { return MulDiv(x, layoutDpi_, 96); };
    MoveWindow(statusLabel_, px(445), px(344), px(645)-px(445), px(showAction ? 386 : 425)-px(344), FALSE);
    SetWindowTextW(statusLabel_, message.For(language_));
    const auto membershipStatus = membership::Status(memberActive_, expiresAt_, language_);
    SetWindowTextW(accountLabel_, membershipStatus.c_str());
    SetWindowTextW(orderButton_, showAction ? action.For(language_) : L"");
    EnableWindow(orderButton_, enabled);
    ShowWindow(orderButton_, showAction ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (childFocused && !IsWindowEnabled(focus)) {
        SetFocus(!locked ? planButtons_[selected_] : retry ? orderButton_ : closeButton_);
    }
    Invalidate();
}

void MembershipDialog::Invalidate() {
    dirty_ = true;
    if (window_) RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE);
}

void MembershipDialog::ReleaseSurface() {
    canvas_.Reset();
    if (surface_) {
        if (previousBitmap_) SelectObject(surface_, previousBitmap_);
        if (surfaceBitmap_) DeleteObject(surfaceBitmap_);
        DeleteDC(surface_);
    } else if (surfaceBitmap_) DeleteObject(surfaceBitmap_);
    surface_ = nullptr;
    surfaceBitmap_ = nullptr;
    previousBitmap_ = nullptr;
    surfaceSize_ = {};
    dirty_ = true;
}

bool MembershipDialog::DrawSurface(HDC reference) {
    if (!reference || !canvas_.body) return false;
    RECT bounds{};
    GetClientRect(window_, &bounds);
    if (!surface_ || surfaceSize_.cx != bounds.right || surfaceSize_.cy != bounds.bottom) {
        ReleaseSurface();
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), bounds.right, -bounds.bottom, 1, 32, BI_RGB};
        void* pixels = nullptr;
        surface_ = CreateCompatibleDC(reference);
        surfaceBitmap_ = CreateDIBSection(reference, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!surface_ || !surfaceBitmap_) { ReleaseSurface(); return false; }
        previousBitmap_ = SelectObject(surface_, surfaceBitmap_);
        surfaceSize_ = {bounds.right, bounds.bottom};
    }
    if (!dirty_) return true;
    if (FAILED(canvas_.EnsureRenderTarget(window_, layoutDpi_, surface_))) return false;
    canvas_.target->BeginDraw();
    DrawScene();
    const auto result = canvas_.target->EndDraw();
    if (FAILED(result)) {
        canvas_.Reset();
        return false;
    }
    dirty_ = false;
    return true;
}

void MembershipDialog::DrawControl(HWND control, HDC dc) {
    if (!dc) return;
    RECT bounds{};
    GetWindowRect(control, &bounds);
    MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
    if (DrawSurface(dc)) {
        BitBlt(dc, 0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top,
            surface_, bounds.left, bounds.top, SRCCOPY);
    } else {
        RECT client{};
        GetClientRect(control, &client);
        FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        wchar_t text[256]{};
        GetWindowTextW(control, text, 256);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, text, -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void MembershipDialog::DrawScene() {
    auto& c = canvas_;
    const Palette p;
    const auto gold = Color(0xB67817), green = Color(0x21A367);
    const auto now = MotionValue::Clock::now();
    const bool syncing = state_ == "paid" && !error_.empty();
    const bool success = showPaid_ && !syncing;
    const auto plan = DisplayedPlan();
    const auto focused = [](HWND control) {
        return GetFocus() == control && !(SendMessageW(control, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    };
    c.target->Clear(p.page);

    c.FillEllipse(CloseX, CloseY, 7, 7, Color(0xFF5F57));
    const float hover = closeHover_.Value(now);
    if (hover > 0.f) {
        c.SetBrush(D2D1::ColorF(0x68110C, .84f * hover));
        c.target->DrawLine({23.2f, 21.2f}, {28.8f, 26.8f}, c.brush.Get(), 1.4f);
        c.target->DrawLine({23.2f, 26.8f}, {28.8f, 21.2f}, c.brush.Get(), 1.4f);
    }
    if (focused(closeButton_)) c.DrawRoundRect(16, 14, 36, 34, 10, p.selected);
    constexpr float avatar = 68;
    const auto silhouette = Color(0x8E8E93);
    c.FillEllipse(avatar, 41, 15, 15, p.card);
    c.FillEllipse(avatar, 36.95f, 4.2f, 4.2f, silhouette);
    c.FillRoundRect(avatar - 8.55f, 41.6f, avatar + 8.55f, 51.35f, 6.75f, silhouette);
    const float nameRight = AccountRight - (memberActive_ ? membership::BadgeWidth * BadgeScale + 6.f : 0.f);
    c.Text(account_.c_str(), c.semibold.Get(), AccountLeft, 22, nameRight, 42, p.text);
    if (memberActive_) {
        const float badgeX = std::min(nameRight, AccountLeft + c.TextWidth(account_, c.semibold.Get())) + 6;
        D2D1_MATRIX_3X2_F transform{};
        c.target->GetTransform(&transform);
        c.target->SetTransform(D2D1::Matrix3x2F::Scale(BadgeScale, BadgeScale, {badgeX, 24}) * transform);
        membership::Badge(c, badgeX, 24);
        c.target->SetTransform(transform);
    }
    const auto membershipStatus = membership::Status(memberActive_, expiresAt_, language_);
    c.Text(membershipStatus.c_str(), c.note.Get(), AccountLeft, 43, AccountRight, 63, memberActive_ ? gold : p.secondary);

    for (int slot = 0; slot < 3; ++slot) {
        const auto index = VisualOrder[slot];
        const float x = static_cast<float>(PlanLeft(slot));
        const float amount = selection_[index].Value(now);
        auto fill = Mix(p.card, Color(0xFFFAEF), amount);
        if (hover_ == PlanBase + index && IsWindowEnabled(planButtons_[index]))
            fill = Mix(fill, Color(0xEDE7DF), .4f);
        c.FillRoundRect(x, PlanTop, x + PlanWidth, PlanBottom, 13, fill);
        if (amount > 0.f)
            c.DrawRoundRect(x + .75f, PlanTop + .75f, x + PlanWidth - .75f, PlanBottom - .75f,
                12.25f, Mix(fill, Color(0xCD9642), amount), 1.5f);
        if (index == plan) {
            c.FillEllipse(x + 108, 100, 7, 7, gold);
            Check(c, x + 104, 96, 8, p.white, 1.5f);
        }
        c.Text(PlanNames[index].For(language_), c.centered.Get(), x + 6, 97, x + 118, 121, p.text);
        const auto price = std::wstring(L"¥") + Prices[index];
        c.Text(price.c_str(), c.hero.Get(), x + 6, 122, x + 118, 160, p.text);
        c.Text(PlanTerms[index].For(language_), c.noteCentered.Get(), x + 6, 162, x + 118, 188, p.secondary);
        if (focused(planButtons_[index]))
            c.DrawRoundRect(x - 2.5f, PlanTop - 2.5f, x + PlanWidth + 2.5f, PlanBottom + 2.5f, 15, p.selected);
    }

    c.FillRoundRect(24, ListTop, 418, 440, 13, p.card);
    c.FillRect(220.6f, 234, 221.4f, 422, p.divider);
    const auto drawList = [&](float x, labels::Text heading, const auto& features, bool member) {
        const auto title = heading.For(language_);
        c.Text(title, c.title.Get(), x, 226, x + ListWidth, 255, p.text);
        if (member) membership::Emblem(c, x + c.TextWidth(title, c.title.Get()) + 7, 231, 17);
        c.FillRect(x, 262, x + ListWidth, 262.7f, p.divider);
        float cy = 283.f;
        for (const auto& feature : features) {
            Check(c, x + 1, cy - 4, 8, member ? gold : p.secondary, 1.6f);
            c.Text(feature.For(language_), c.body.Get(), x + (language_ == "en" ? 16 : 21), cy - 11,
                x + ListWidth + 14, cy + 11, p.text);
            cy += 26.f;
        }
    };
    drawList(FreeX, FreeHeading, FreeFeatures, false);
    drawList(MemberX, MemberHeading, MemberFeatures, true);

    c.FillRoundRect(434, 84, 656, 440, 13, p.card);
    c.Text(PlanNames[plan].For(language_), c.centered.Get(), 444, 91, 646, 113, p.secondary);
    const auto price = std::wstring(L"¥") + Prices[plan];
    D2D1_MATRIX_3X2_F previous{};
    c.target->GetTransform(&previous);
    c.target->SetTransform(D2D1::Matrix3x2F::Scale(1.3f, 1.3f, {545, 128}) * previous);
    c.Text(price.c_str(), c.hero.Get(), 490, 110, 600, 146, p.text);
    c.target->SetTransform(previous);
    c.FillRoundRect(449, 147, 641, 339, 12, p.white);
    const bool displayCode = CanDisplayCode();
    if (state_ == "verifying" || syncing) {
        c.FillEllipse(545, 243, 32, 32, Color(0xFFF5E6));
        c.SetBrush(gold);
        c.target->DrawEllipse(D2D1::Ellipse({545, 243}, 20, 20), c.brush.Get(), 2.5f);
        c.target->DrawLine({545, 231}, {545, 243}, c.brush.Get(), 2.5f);
        c.target->DrawLine({545, 243}, {555, 249}, c.brush.Get(), 2.5f);
    } else if (displayCode) {
        DrawQr(c, qrRect_, layoutDpi_, size_, modules_);
    } else if (success || lifetime_) {
        c.FillEllipse(545, 224, 32, 32, Color(0xEAF6EE));
        Check(c, 531, 212, 28, green, 3.f);
        c.Text((success ? Success : Active).For(language_), c.button.Get(), 453, 267, 637, 299, p.text);
    } else {
        const auto ink = Color(0xD1B68D);
        for (const auto& point : {D2D1::Point2F(517, 207), D2D1::Point2F(551, 207), D2D1::Point2F(517, 241)})
            c.DrawRoundRect(point.x, point.y, point.x + 23, point.y + 23, 4, ink, 2.f);
        for (const float x : {553.f, 565.f}) for (const float y : {243.f, 255.f})
            c.FillRoundRect(x, y, x + 8, y + 8, 2, ink);
        c.Text(Wechat.For(language_), c.noteCentered.Get(), 453, 274, 637, 310, p.secondary);
    }
    wchar_t status[256]{}, action[128]{};
    GetWindowTextW(statusLabel_, status, 256);
    GetWindowTextW(orderButton_, action, 128);
    if (displayCode && error_.empty()) {
        const auto left = 545.f - (c.TextWidth(status, c.semibold.Get()) + 28.f) * .5f;
        DrawWeChat(c, left, 355);
        c.Text(status, c.semibold.Get(), left + 28, 344, 645, 386, p.text);
    } else {
        c.Text(status, c.noteCentered.Get(), 445, 344, 645, action[0] ? 386.f : 425.f,
            success ? green : !error_.empty() ? Color(0xA46431) : p.secondary);
    }
    if (IsWindowEnabled(orderButton_)) {
        c.FillRoundRect(449, 389, 641, 425, 9, hover_ == Order ? Color(0x925C28) : Color(0xA66D32));
        c.Text(action, c.button.Get(), 452, 389, 638, 425, p.white);
        if (focused(orderButton_)) c.DrawRoundRect(446, 386, 644, 428, 11, p.selected);
    } else {
        c.Text(action, c.noteCentered.Get(), 449, 389, 641, 425, success ? green : p.secondary);
    }
}

void MembershipDialog::Paint() {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(window_, &paint);
    if (DrawSurface(dc)) BitBlt(dc, 0, 0, surfaceSize_.cx, surfaceSize_.cy, surface_, 0, 0, SRCCOPY);
    else {
        RECT bounds{};
        GetClientRect(window_, &bounds);
        FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    }
    EndPaint(window_, &paint);
}
}
