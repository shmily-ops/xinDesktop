#pragma once
#include <windows.h>
#include <oleacc.h>
#include <servprov.h>
#include <wrl/client.h>
#include <atomic>

namespace lume::platform::windows {
// Some CEF hosts publish only the native frame until a client asks for IA2.
// This is a best-effort discovery hint, never a source of playback state.
inline void RequestPlayerAccessibility(HWND root) {
    if (!root || !IsWindowVisible(root) || IsIconic(root)) return;
    wchar_t name[64]{};
    if (!GetClassNameW(root, name, 64) || lstrcmpW(name, L"OrpheusBrowserHost")) return;
    // One outstanding provider request, including when a third-party COM
    // object stalls. The caller continues polling UIA on its normal schedule.
    static std::atomic<ULONGLONG> next{0};
    const auto now = GetTickCount64();
    auto due = next.load();
    if (now < due || !next.compare_exchange_strong(due, ~0ULL)) return;
    const auto request = [](PTP_CALLBACK_INSTANCE, void* context) {
        const auto window = static_cast<HWND>(context);
        const auto probe = [window] {
            DWORD owner = 0, renderer = 0;
            if (!GetWindowThreadProcessId(window, &owner) || owner == GetCurrentProcessId()) return;
            // Never pass a null parent to FindWindowEx: that would search the desktop.
            const auto cef = FindWindowExW(window, nullptr, L"CefBrowserWindow", nullptr);
            const auto widget = cef ? FindWindowExW(cef, nullptr, L"Chrome_WidgetWin_0", nullptr) : nullptr;
            const auto child = widget ? FindWindowExW(widget, nullptr, L"Chrome_RenderWidgetHostHWND", nullptr) : nullptr;
            if (!child || !IsChild(window, child) || !GetWindowThreadProcessId(child, &renderer) || owner != renderer) return;
            DWORD_PTR result = 0;
            if (!SendMessageTimeoutW(child, WM_GETOBJECT, 0, static_cast<LPARAM>(OBJID_CLIENT),
                    SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 100, &result) || !result) return;
            using Microsoft::WRL::ComPtr;
            ComPtr<IAccessible> client;
            ComPtr<IServiceProvider> services;
            if (FAILED(ObjectFromLresult(static_cast<LRESULT>(result), IID_IAccessible, 0,
                    reinterpret_cast<void**>(client.GetAddressOf()))) || !client || FAILED(client.As(&services))) return;
            constexpr GUID accessible2{0xe89f726e, 0xc4f4, 0x4c19, {0xbb,0x19,0xb6,0x47,0xd7,0xfa,0x84,0x78}};
            ComPtr<IUnknown> ia2;
            services->QueryService(IID_IAccessible, accessible2, reinterpret_cast<void**>(ia2.GetAddressOf()));
        };
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            probe();
            CoUninitialize();
        }
        next.store(GetTickCount64() + 30000);
    };
    if (!TrySubmitThreadpoolCallback(request, root, nullptr)) next.store(now + 30000);
}
} // namespace lume::platform::windows
