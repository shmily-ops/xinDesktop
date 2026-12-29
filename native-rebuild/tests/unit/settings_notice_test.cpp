#include "apps/settings-shell/settings_notice.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using lume::remake::NoticeKind;
using Microsoft::WRL::ComPtr;
struct Scenario {
    NoticeKind kind;
    const char* name;
    const wchar_t *title, *primary, *secondary;
};
constexpr Scenario Cases[] = {
    {NoticeKind::GuestQuota, "guest", L"免费额度已用尽", L"去登录", L"暂不登录"},
    {NoticeKind::MemberQuota, "quota", L"免费额度已用尽", L"开通会员", L"暂不开通"},
    {NoticeKind::MemberFeature, "feature", L"此功能为会员专属", L"开通会员", L"暂不开通"},
    {NoticeKind::GuestFeature, "guest-feature", L"此功能为会员专属", L"去登录", L"暂不登录"},
    {NoticeKind::VipQuota, "vip-quota", L"系统繁忙", L"知道了", nullptr},
    {NoticeKind::Update, "update", L"发现新版本", L"查看更新", L"稍后再说"},
    {NoticeKind::RemoveWallpaper, "remove", L"移除壁纸？", L"移除", L"取消"}
};
void Check(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}
bool Contains(HWND window, const wchar_t* wanted) {
    wchar_t text[512]{};
    GetWindowTextW(window, text, 512);
    return std::wcsstr(text, wanted) != nullptr;
}
bool Accessible(HWND window, const wchar_t* wanted) {
    if (Contains(window, wanted)) return true;
    struct Search { const wchar_t* text; bool found; } search{wanted, false};
    EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL {
        auto& s = *reinterpret_cast<Search*>(data);
        s.found = Contains(child, s.text);
        return !s.found;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

void SaveFrame(HWND window, RECT client, const std::filesystem::path& path) {
    const UINT width = static_cast<UINT>(client.right), height = static_cast<UINT>(client.bottom);
    std::vector<BYTE> image(static_cast<std::size_t>(width) * height * 4);
    const HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), client.right, -client.bottom, 1, 32, BI_RGB};
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    Check(dc && bitmap && pixels, "create capture surface");
    const auto previous = SelectObject(dc, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    std::copy_n(static_cast<BYTE*>(pixels), image.size(), image.data());
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    // GDI's reserved byte is not an alpha channel. Check interior contrast
    // separately so a blank panel with rounded corners cannot pass.
    int lo = 255, hi = 0;
    for (UINT y = 0; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            const auto index = (static_cast<std::size_t>(y) * width + x) * 4;
            image[index + 3] = 255;
            if (x < width / 8 || x >= 7 * width / 8 || y < height / 8 || y >= 3 * height / 4) continue;
            const int brightness = (image[index] + image[index + 1] + image[index + 2]) / 3;
            lo = std::min(lo, brightness);
            hi = std::max(hi, brightness);
        }
    }
    Check(hi - lo > 60, "printed dialog contains visible content");
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(width, height)), "initialize PNG evidence");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    Check(SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat32bppBGRA &&
        SUCCEEDED(frame->WritePixels(height, width * 4, static_cast<UINT>(image.size()), image.data())) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()), "write notice PNG");
}

struct Fixture {
    HWND owner;
    const std::filesystem::path& output;
    const Scenario& scenario;
    std::string language;
    UINT dpi;
    int action;
    bool clicked = false;
    std::exception_ptr failure{};
    static inline Fixture* current = nullptr;

    static void CALLBACK Tick(HWND, UINT, UINT_PTR id, DWORD) {
        if (!current) return;
        HWND dialog = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
            wchar_t name[64]{};
            GetClassNameW(window, name, 64);
            if (std::wcscmp(name, L"#32770")) return TRUE;
            *reinterpret_cast<HWND*>(data) = window;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&dialog));
        if (!dialog || !IsWindowVisible(dialog)) return;
        try {
            Check(!current->clicked, "button click must terminate the modal dialog");
            current->Inspect(dialog);
            current->clicked = true;
            if (current->action == VK_RETURN || current->action == VK_ESCAPE) {
                MSG key{GetFocus(), WM_KEYDOWN, static_cast<WPARAM>(current->action), 1};
                Check(IsDialogMessageW(dialog,&key) != FALSE, "keyboard dismissal was handled");
            } else {
                SendMessageW(GetDlgItem(dialog, current->action), BM_CLICK, 0, 0);
            }
        } catch (...) {
            current->failure = std::current_exception();
            KillTimer(nullptr, id);
            EndDialog(dialog, IDCANCEL);
        }
    }
    void Inspect(HWND dialog) const {
        Check(GetWindow(dialog, GW_OWNER) == owner && !IsWindowEnabled(owner), "dialog is modal to settings");
        SetActiveWindow(dialog);
        RECT bounds{}, client{};
        GetWindowRect(dialog, &bounds);
        const int width = MulDiv(336, static_cast<int>(dpi), 96);
        const int height = MulDiv(scenario.kind == NoticeKind::VipQuota ? 174 : 198, static_cast<int>(dpi), 96);
        bounds.right = bounds.left + width;
        bounds.bottom = bounds.top + height;
        SendMessageW(dialog, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&bounds));
        GetClientRect(dialog, &client);
        Check(std::abs(client.right - width) <= 1 && std::abs(client.bottom - height) <= 1, "DPI scales the notice");
        const auto button = [&](int id, const wchar_t* expected) {
            const HWND child = GetDlgItem(dialog, id);
            RECT r{};
            Check(child && IsWindowVisible(child) && IsWindowEnabled(child) && GetWindowRect(child, &r) &&
                !IsRectEmpty(&r), "action is visible and enabled");
            MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT*>(&r), 2);
            Check(r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom,
                "button hit target fits inside the notice");
            Check(GetWindowTextLengthW(child) > 0 && (language != "zh-CN" || Contains(child, expected)),
                "button accessible name matches its action");
            return r;
        };
        const auto primary = button(IDOK, scenario.primary);
        if (scenario.secondary) {
            const auto secondary = button(IDCANCEL, scenario.secondary);
            RECT overlap{};
            Check(!IntersectRect(&overlap, &primary, &secondary), "primary and secondary targets do not overlap");
        } else {
            Check(!GetDlgItem(dialog, IDCANCEL) && GetFocus() == GetDlgItem(dialog, IDOK) &&
                std::abs(primary.left + primary.right - width) <= 3, "single centered confirmation");
            const auto title = language == "en" ? L"System busy" : language == "zh-TW" ? L"系統繁忙" : L"系统繁忙";
            Check(Contains(dialog, title) && GetWindowTextLengthW(dialog) == static_cast<int>(std::wcslen(title)) &&
                !Accessible(dialog, L"35"), "busy notice has a title and no quota subtitle");
        }
        if (language == "zh-CN") Check(Accessible(dialog, scenario.title), "accessible Simplified Chinese title");
        if (scenario.kind == NoticeKind::Update) Check(Accessible(dialog, L"1.2.1"), "available version is exposed");
        if (scenario.kind == NoticeKind::RemoveWallpaper) {
            Check(GetFocus() == GetDlgItem(dialog, IDCANCEL), "cancel has initial focus for removal");
            Check(Accessible(dialog, language == "en" ? L"local copy" :
                language == "zh-TW" ? L"本機副本" : L"本地副本"), "removal explains its scope");
        }
        if (action == IDOK) SaveFrame(dialog, client, output / (language + "-" + std::to_string(dpi) +
            "-" + scenario.name + ".png"));
    }
    void Run() {
        SetActiveWindow(owner);
        SetFocus(owner);
        current = this;
        const auto timer = SetTimer(nullptr, 0, 25, Tick);
        Check(timer != 0, "arm isolated notice driver");
        const bool accepted = lume::remake::ShowSettingsNotice(owner, language, scenario.kind,
            scenario.kind == NoticeKind::Update ? L"1.2.1" : L"");
        KillTimer(nullptr, timer);
        current = nullptr;
        if (failure) {
            std::cerr << scenario.name << " " << language << " " << dpi << " DPI action " << action << ": ";
            std::rethrow_exception(failure);
        }
        Check(clicked && accepted == (action == IDOK || (action == VK_RETURN && !scenario.secondary)),
            "return value matches the pressed action");
        Check(IsWindowEnabled(owner) != FALSE, "settings is enabled again after dismissal");
    }
};
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto output = std::filesystem::absolute(argv[1]);
    std::filesystem::create_directories(output);
    const auto name = L"LumeSettingsNotice-" + std::to_wstring(GetCurrentProcessId());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return 2;
    int result = 0;
    std::thread runner([&] {
        if (!SetThreadDesktop(desktop) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            result = 2;
            return;
        }
        const auto owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Settings", WS_POPUP | WS_VISIBLE,
            30, 30, 740, 690, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        try {
            Check(owner != nullptr, "private settings owner");
            for (const auto& scenario : Cases) {
                for (const auto language : {"zh-CN", "zh-TW", "en"}) {
                    for (const UINT dpi : {96u, 120u, 192u}) {
                        Fixture{owner, output, scenario, language, dpi, IDOK}.Run();
                        Fixture{owner, output, scenario, language, dpi, scenario.secondary ? IDCANCEL : VK_ESCAPE}.Run();
                        if (!scenario.secondary)
                            Fixture{owner, output, scenario, language, dpi, VK_RETURN}.Run();
                        if (scenario.kind == NoticeKind::RemoveWallpaper && dpi == 120)
                            for (const int key : {VK_ESCAPE, VK_RETURN})
                                Fixture{owner, output, scenario, language, dpi, key}.Run();
                    }
                }
            }
        } catch (const std::exception& error) {
            std::cerr << "FAIL settings notice: " << error.what() << '\n';
            result = 1;
        }
        if (owner) DestroyWindow(owner);
        CoUninitialize();
    });
    runner.join();
    CloseDesktop(desktop);
    if (!result) std::cout << "PASS settings notices: 7 kinds, 3 languages, 96/120/192 DPI, buttons and keyboard, 63 PNGs\n";
    return result;
}
