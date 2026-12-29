#pragma once
#include "apps/settings-shell/ui/settings_canvas.h"
#include "core/ui/account_page_protocol.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace lume::remake {
// Presentation only. The shared account session owns the order and polling, so
// closing this dialog does not cancel a pending payment.
class MembershipDialog final {
public:
    using Send = std::function<void(const ui::AccountPageCommand&)>;
    void Show(HWND owner, HINSTANCE instance, std::string language, std::wstring account, bool lifetime, Send send,
              bool memberActive = false, std::wstring expiresAt = {});
    void SetMembership(bool active, std::wstring expiresAt);
    void Update(const nlohmann::json& snapshot);
    void Reset();
private:
    static INT_PTR CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK ControlProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    INT_PTR Handle(HWND, UINT, WPARAM, LPARAM);
    void Layout(UINT dpi);
    void LayoutAccount();
    bool SelectedPendingOrder() const;
    bool CanDisplayCode() const;
    int DisplayedPlan() const;
    void QueueCheckout();
    void ArmCheckout();
    void CancelCheckout(bool withdrawSwitch = false);
    void Render();
    void Paint();
    void Invalidate();
    void ReleaseSurface();
    bool DrawSurface(HDC reference);
    void DrawScene();
    void DrawControl(HWND control, HDC dc);
    void AnimateSelection(bool snap = false);
    HWND window_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HWND heading_ = nullptr, accountLabel_ = nullptr, statusLabel_ = nullptr;
    HWND planButtons_[3]{}, orderButton_ = nullptr, closeButton_ = nullptr;
    HFONT font_ = nullptr;
    SettingsCanvas canvas_;
    HDC surface_ = nullptr;
    HBITMAP surfaceBitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    SIZE surfaceSize_{};
    std::array<MotionValue, 3> selection_;
    MotionValue closeHover_;
    RECT qrRect_{};
    Send send_;
    std::string language_, state_ = "idle", plan_, error_, code_;
    std::wstring account_, expiresAt_;
    std::vector<unsigned char> modules_;
    int size_ = 0, selected_ = 0, hover_ = -1;
    ULONGLONG checkoutDue_ = 0;
    UINT layoutDpi_ = 96;
    bool lifetime_ = false, memberActive_ = false, showPaid_ = false, paidDismissed_ = false;
    bool dirty_ = true, animationsEnabled_ = true;
};
}
