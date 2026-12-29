#include "apps/settings-shell/membership_dialog.h"
#include <commctrl.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using lume::remake::MembershipDialog;
using Microsoft::WRL::ComPtr;
unsigned checks = 0;
void Check(bool ok, const char* text) {
    ++checks;
    if (!ok) throw std::runtime_error(text);
}
struct Capture {
    unsigned width, height;
    std::vector<BYTE> pixels;
};
Capture Frame(HWND window, const std::filesystem::path& file) {
    RECT rect{};
    GetClientRect(window, &rect);
    Capture image{static_cast<unsigned>(rect.right), static_cast<unsigned>(rect.bottom), {}};
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
    const auto screen = GetDC(window);
    const auto dc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), rect.right, -rect.bottom, 1, 32, BI_RGB};
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    Check(dc && bitmap && pixels, "create dialog capture surface");
    const auto previous = SelectObject(dc, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    std::copy_n(static_cast<BYTE*>(pixels), image.pixels.size(), image.pixels.data());
    for (std::size_t index = 3; index < image.pixels.size(); index += 4)
        image.pixels[index] = 255;
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(window, screen);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(image.width, image.height)), "initialize PNG evidence");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    Check(SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat32bppBGRA &&
        SUCCEEDED(frame->WritePixels(image.height, image.width * 4, static_cast<UINT>(image.pixels.size()),
        image.pixels.data())) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()), "write rendered dialog PNG");
    return image;
}
bool ChildText(HWND window, const std::wstring& wanted) {
    struct Search { const std::wstring& wanted; bool found = false; } search{wanted};
    EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL {
        auto& value = *reinterpret_cast<Search*>(data);
        wchar_t text[1024]{};
        GetWindowTextW(child, text, 1024);
        if (text == value.wanted) { value.found = true; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}
struct Fixture {
    MembershipDialog dialog;
    std::filesystem::path output;
    std::string language;
    std::wstring account = L"hloong";
    std::string suffix;
    UINT dpi = 120;
    UINT_PTR timer = 0;
    unsigned phase = 0, orders = 0, ticks = 0, openingTicks = 0;
    std::string lastPlan;
    std::exception_ptr failure;
    HWND window = nullptr;
    static inline Fixture* current = nullptr;
    static void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
        auto& self = *current;
        try { self.Step(); }
        catch (...) {
            self.failure = std::current_exception();
            KillTimer(nullptr, self.timer);
            if (self.window) SendMessageW(self.window, WM_CLOSE, 0, 0);
        }
    }
    void Step() {
        if (!window) {
            EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM data) -> BOOL {
                wchar_t name[64]{};
                if (GetClassNameW(candidate, name, 64) && !wcscmp(name, L"#32770"))
                    *reinterpret_cast<HWND*>(data) = candidate;
                return TRUE;
            }, reinterpret_cast<LPARAM>(&window));
            Check(window != nullptr, "membership dialog is created");
        }
        const auto expiry = language == "en" ? L"VIP member · Expires 2027-01-08" :
            language == "zh-TW" ? L"VIP 會員，2027-01-08 到期" : L"VIP 会员，2027-01-08 到期";
        const auto label = language + "-" + std::to_string(dpi) + suffix;
        if (phase == 0) {
            // DialogBox can dispatch our first timer before its initial show
            // when loading a font takes longer than the timer interval.
            if (!IsWindowVisible(window)) {
                if (!openingTicks) std::cout << "Waiting for initial show: " << label << '\n';
                Check(++openingTicks < 50, "membership dialog becomes visible on the isolated desktop");
                return;
            }
            RECT bounds{};
            GetWindowRect(window, &bounds);
            SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&bounds));
            RECT client{};
            GetClientRect(window, &client);
            const float scale = static_cast<float>(client.right) / 680;
            Check(client.right <= static_cast<LONG>(680 * dpi / 96) &&
                std::abs(client.bottom - 464 * scale) <= 2, "compact dialog keeps its aspect ratio and DPI fit");
            for (const int id : {100, 101, 102, 110, 120, 121, IDCANCEL}) {
                RECT child{};
                Check(GetWindowRect(GetDlgItem(window, id), &child) && !IsRectEmpty(&child),
                    "each interactive control and accessible list has a layout");
                MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&child), 2);
                Check(child.left >= 0 && child.top >= 0 && child.right <= client.right && child.bottom <= client.bottom,
                    "interactive controls and benefit lists stay inside the compact dialog");
            }
            RECT monthly{}, yearly{}, lifetime{};
            GetWindowRect(GetDlgItem(window, 100), &monthly);
            GetWindowRect(GetDlgItem(window, 101), &yearly);
            GetWindowRect(GetDlgItem(window, 102), &lifetime);
            Check(monthly.right < yearly.left && yearly.right < lifetime.left,
                "plans run from monthly to yearly to lifetime from left to right");
            for (const int id : {100, 101, 102, IDCANCEL}) {
                RECT control{};
                GetWindowRect(GetDlgItem(window, id), &control);
                const POINT point{(control.left + control.right) / 2, (control.top + control.bottom) / 2};
                Check(SendMessageW(window, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)) != HTCAPTION,
                    "title drag region does not steal plan or close clicks");
            }
            Check(!ChildText(window, L"一次付款 · 确认收款后自动开通") &&
                !ChildText(window, L"一次付款 · 確認收款後自動開通") &&
                !ChildText(window, L"One payment. Automatic activation after confirmation."),
                "removed footer is absent from the native controls");
            Check(ChildText(window, expiry), "verified membership expiry is visible and accessible");
            const auto speed = language == "en" ? L"High-speed downloads" :
                language == "zh-TW" ? L"極速下載" : L"极速下载";
            wchar_t benefits[512]{}, freeBenefits[512]{};
            GetDlgItemTextW(window, 121, benefits, 512);
            GetDlgItemTextW(window, 120, freeBenefits, 512);
            Check(wcsstr(benefits, speed) && !wcsstr(freeBenefits, speed),
                "high-speed downloads are listed only in the member benefits");
            const auto wallpapers = language == "en" ? L"Featured wallpapers" :
                language == "zh-TW" ? L"精選桌布" : L"精选壁纸";
            Check(wcsstr(benefits, wallpapers) && wcsstr(freeBenefits, wallpapers) &&
                !wcspbrk(benefits, L"0123456789") && !wcspbrk(freeBenefits, L"0123456789"),
                "both lists show featured wallpapers without a numeric allowance");
            Check(!GetDlgItem(window, 122) && !wcsstr(benefits, L"QQ"),
                "the previous contact information is absent from the native controls");
            const auto close = GetDlgItem(window, IDCANCEL);
            RECT hit{};
            GetClientRect(close, &hit);
            const POINT dot{std::lround(26*scale), std::lround(24*scale)};
            Check(hit.right >= 32*scale-1 && hit.bottom >= 32*scale-1 &&
                ChildWindowFromPoint(window, dot) == close,
                "top-left red dot owns the full native close target");
            const auto normal = Frame(window, output / (label + "-member.png"));
            const auto pixel = (static_cast<std::size_t>(dot.y)*normal.width + dot.x)*4;
            Check(normal.pixels[pixel+2] > 245 && normal.pixels[pixel+1] < 105 && normal.pixels[pixel] < 100,
                "red close dot is visible at the settings-window position");
            if (label == "zh-CN-120") {
                std::filesystem::create_directories(output / "interaction");
                SendMessageW(close, WM_MOUSEMOVE, 0, MAKELPARAM(hit.right/2, hit.bottom/2));
                // Keep the simulated pointer still until the 90 ms hover has settled.
                std::this_thread::sleep_for(std::chrono::milliseconds(110));
                const auto hovered = Frame(window, output / "interaction" / "hover.png");
                Check(hovered.pixels[pixel+2] < 200, "hover reveals the dark close mark inside the dot");
                SendMessageW(close, WM_MOUSELEAVE, 0, 0);
            }
            SendMessageW(GetDlgItem(window, 101), BM_CLICK, 0, 0);
            ++phase;
        } else if (phase == 1) {
            if (++ticks < 7) return;
            Check(orders == 1 && lastPlan == "yearly", "changing plan dispatches exactly one selected order");
            dialog.Update({{"status","pending"},{"planId","yearly"},
                {"codeUrl","weixin://wxpay/bizpayurl?pr=LumeIsolatedFixture1234567890"},{"error",""}});
            Frame(window, output / (label + "-yearly.png"));
            dialog.Update({{"status","verifying"},{"planId","yearly"},{"error",""}});
            Check(!IsWindowEnabled(GetDlgItem(window, 100)) && !IsWindowEnabled(GetDlgItem(window, 110)),
                "verification prevents another payment while retaining close");
            Check(IsWindowEnabled(GetDlgItem(window, IDCANCEL)) != FALSE, "verification keeps dismissal available");
            Check(!IsWindowVisible(GetDlgItem(window, 110)) && GetFocus() == GetDlgItem(window, IDCANCEL),
                "verification moves focus to close without a redundant payment action");
            Frame(window, output / (label + "-verifying.png"));
            dialog.Update({{"status","pending"},{"planId","yearly"},
                {"codeUrl","weixin://wxpay/bizpayurl?pr=LumeIsolatedFixture1234567890"},{"error",""}});
            dialog.SetMembership(true, {});
            const auto lifetime = language == "en" ? L"VIP member · Lifetime" :
                language == "zh-TW" ? L"VIP 會員，永久有效" : L"VIP 会员，永久有效";
            Check(ChildText(window, lifetime) && !IsWindowEnabled(GetDlgItem(window, 100)),
                "verified lifetime profile updates the header and prevents redundant purchase");
            Check(IsDlgButtonChecked(window, 102) == BST_CHECKED && !IsWindowVisible(GetDlgItem(window, 110)),
                "lifetime membership supersedes an earlier unpaid yearly order");
            Frame(window, output / (label + "-lifetime.png"));
            dialog.SetMembership(false, {});
            const auto inactive = language == "en" ? L"No active membership" :
                language == "zh-TW" ? L"尚未開通會員" : L"尚未开通会员";
            Check(ChildText(window, inactive) && IsWindowEnabled(GetDlgItem(window, 100)),
                "nonmember state clears the expiry and restores plan selection");
            Check(IsDlgButtonChecked(window, 101) == BST_CHECKED && IsWindowVisible(GetDlgItem(window, 110)),
                "the pending order retains its original plan when the profile changes");
            Frame(window, output / (label + "-standard.png"));
            dialog.Update({{"status","error"},{"planId","yearly"},{"error","service"}});
            Check(IsWindowEnabled(GetDlgItem(window, 110)) != FALSE, "payment error retains a retry action");
            Frame(window, output / (label + "-error.png"));
            dialog.Update({{"status","timeout"},{"planId","yearly"},{"error",""}});
            Check(IsWindowEnabled(GetDlgItem(window, 110)) != FALSE, "expired order can generate another code");
            Frame(window, output / (label + "-expired.png"));
            dialog.Update({{"status","paid"},{"planId","yearly"},{"error",""}});
            Check(ChildText(window, inactive),
                "an old receipt cannot revive expired membership benefits");
            dialog.SetMembership(true, L"2027-01-08T00:00:00Z");
            Check(ChildText(window, expiry) && !GetDlgItem(window, 122),
                "verified renewal restores the expiry without an extra contact control");
            KillTimer(nullptr, timer);
            if (language == "en" || dpi == 96) {
                MSG key{GetFocus(), WM_KEYDOWN, VK_ESCAPE, 1};
                Check(IsDialogMessageW(window, &key) != FALSE, "Escape is handled by the native dialog");
            } else {
                const auto close = GetDlgItem(window, IDCANCEL);
                RECT hit{};
                GetClientRect(close, &hit);
                const auto point = MAKELPARAM(hit.right/2, hit.bottom/2);
                SendMessageW(close, WM_LBUTTONDOWN, MK_LBUTTON, point);
                SendMessageW(close, WM_LBUTTONUP, 0, point);
            }
            Check(!IsWindowVisible(window) && orders == 1, "dismissal hides the dialog without a new checkout");
            ++phase;
        }
    }
    void Run() {
        current = this;
        dialog.Update({{"status","pending"},{"planId","monthly"},
            {"codeUrl","weixin://wxpay/bizpayurl?pr=LumeIsolatedFixture1234567890"},{"error",""}});
        timer = SetTimer(nullptr, 0, 40, Tick);
        Check(timer != 0, "arm isolated dialog fixture");
        dialog.Show(nullptr, GetModuleHandleW(nullptr), language, account, false,
            [this](const lume::ui::AccountPageCommand& command) {
                if (command.action == lume::ui::AccountAction::MembershipCheckout) {
                    ++orders;
                    lastPlan = command.value;
                    dialog.Update({{"status","creating"},{"planId",command.value},{"error",""}});
                }
            }, true, L"2027-01-08T00:00:00Z");
        KillTimer(nullptr, timer);
        current = nullptr;
        if (failure) std::rethrow_exception(failure);
        Check(phase == 2, "dialog fixture completes all states");
        dialog.Reset();
    }
};
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const std::filesystem::path output = std::filesystem::absolute(argv[1]);
    std::filesystem::create_directories(output);
    const auto name = L"LumeMembership-" + std::to_wstring(GetCurrentProcessId());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return 2;
    int result = 0;
    std::thread runner([&] {
        if (!SetThreadDesktop(desktop) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) { result = 2; return; }
        try {
            for (const auto language : {"zh-CN", "zh-TW", "en"}) {
                Fixture fixture;
                fixture.output = output;
                fixture.language = language;
                fixture.Run();
            }
            for (const UINT dpi : {96u, 192u}) {
                Fixture fixture;
                fixture.output = output;
                fixture.language = "zh-CN";
                fixture.dpi = dpi;
                fixture.Run();
            }
            Fixture longName;
            longName.output = output;
            longName.language = "en";
            longName.account = L"A very long account display name that exceeds the available membership header width";
            longName.suffix = "-long-name";
            longName.Run();
        } catch (const std::exception& error) { std::cerr << "FAIL membership dialog " << error.what() << '\n'; result = 1; }
        CoUninitialize();
    });
    runner.join();
    CloseDesktop(desktop);
    if (!result) std::cout << "PASS membership dialog " << checks <<
        " checks, compact native controls, 3 languages, 96/120/192 DPI, QR frames and verified membership states\n";
    return result;
}
