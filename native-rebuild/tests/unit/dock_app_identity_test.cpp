// In-memory Shell links and hidden windows owned by this test only.
#include "platform/windows/dock/dock_app_identity.h"
#include <shlobj.h>
#include <propkey.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <cstdlib>
#include <iostream>

namespace {
using namespace lume::platform::windows::dock_identity;
using Microsoft::WRL::ComPtr;
void Require(bool ok, int line) {
    if (!ok) { std::cerr << "Dock identity failed at " << line << '\n'; std::exit(1); }
}
#define Check(expr) Require((expr), __LINE__)

void Set(IPropertyStore* store, REFPROPERTYKEY key, const wchar_t* text) {
    PROPVARIANT value{};
    if (text) {
        value.vt = VT_LPWSTR;
        value.pwszVal = const_cast<wchar_t*>(text);
    }
    Check(SUCCEEDED(store->SetValue(key, value)));
}

void Scenario() {
    Check(SharedHost(L"C:\\Browsers\\CHROME.EXE") && SharedHost(L"msedge_proxy.exe"));
    Check(SharedHost(L"C:/Windows/System32/ApplicationFrameHost.exe"));
    Check(SharedHost(L"C:\\Program Files\\WindowsApps\\Example_1\\x.exe"));
    Check(!SharedHost(L"C:\\Example\\customchrome.exe"));
    Check(ShortcutAppId("shell:AppsFolder\\Example_123!Editor") == "example_123!editor");
    Check(ShortcutAppId("C:\\Apps\\Editor.exe").empty());
    Check(ShortcutAppId("shell:AppsFolder\\Example/invalid").empty());

    ComPtr<IShellLinkW> link;
    ComPtr<IPropertyStore> store;
    Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))));
    Check(SUCCEEDED(link.As(&store)));
    const auto shortcut = [&](const wchar_t* path, const wchar_t* args, const wchar_t* id, bool preserve) {
        Check(SUCCEEDED(link->SetPath(path)) && SUCCEEDED(link->SetArguments(args)));
        Set(store.Get(), PKEY_AppUserModel_ID, id);
        Check(RequiresShortcut(link.Get(), path) == preserve);
        return ShortcutAppId(link.Get());
    };
    constexpr auto browser = L"C:\\Google\\Chrome\\Application\\chrome.exe";
    constexpr auto profile = L"--profile-directory=\"Profile 1\"";
    Check(shortcut(L"C:\\Apps\\Editor.exe", L"", L"Example.Editor", false) == "example.editor");
    Check(shortcut(L"C:\\Apps\\cmd.exe", L"/c example", L"Windows.Cmd", true).empty());
    Check(shortcut(L"C:\\Windows\\explorer.exe", L"shell:AppsFolder\\Example_123!App", nullptr, true) ==
          "example_123!app");
    Check(shortcut(browser, L"", L"Chrome", false) == "chrome");
    Check(shortcut(browser, profile, L"Chrome", true).empty());
    Check(shortcut(browser, profile, L"Chrome.UserData.Profile1", true) == "chrome.userdata.profile1");
    Check(shortcut(browser, profile, L"Chrome.UserData.Profile2", true).empty());
    Check(shortcut(browser, L"https://example.invalid/", L"Chrome", true).empty());
    Check(shortcut(browser, L"--app-id=abcdefghijklmnopabcdefghijklmnop",
                   L"Chrome._crx_abcdefghijklmnopabcdefghijklmnop", true) ==
          "chrome._crx_abcdefghijklmnopabcdefghijklmnop");
    Check(shortcut(browser, L"--app-id=abcdefghijklmnopabcdefghijklmnop", L"Chrome", true).empty());
    Check(SUCCEEDED(link->SetIconLocation(L"C:\\Example\\Profile 1\\Google Profile.ico", 0)));
    const auto key = shortcut(browser, profile, L"Chrome", true);
    Check(key.find("profile:") == 0 && key.find("example") == key.npos);
    Check(shortcut(browser, L"--profile-directory=\"Profile 2\"", L"Chrome", true).empty());

    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                         GetModuleHandleW(nullptr), nullptr);
    Check(window != nullptr);
    ComPtr<IPropertyStore> properties;
    Check(SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&properties))));
    const DWORD pid = GetCurrentProcessId();
    std::map<DWORD, std::string> cache{{pid, "package_123!fallback"}};
    Check(WindowAppId(window, pid, &cache) == "package_123!fallback");
    Set(properties.Get(), PKEY_AppUserModel_ID, L"Chrome.ProfileHash");
    Set(properties.Get(), PKEY_AppUserModel_RelaunchIconResource, L"\"c:\\example\\PROFILE 1\\Google Profile.ico\",0");
    Check(WindowAppId(window, pid, &cache) == key);
    Set(properties.Get(), PKEY_AppUserModel_ID, L"Chrome._app_Example");
    Check(WindowAppId(window, pid, &cache) == "chrome._app_example");
    Set(properties.Get(), PKEY_AppUserModel_ID, L"Example_123!Second");
    Check(WindowAppId(window, pid, &cache) == "example_123!second");
    Check(WindowAppId(window, pid + 1, &cache).empty());
    Set(properties.Get(), PKEY_AppUserModel_RelaunchIconResource, nullptr);
    Set(properties.Get(), PKEY_AppUserModel_ID, nullptr);
    properties.Reset();
    DestroyWindow(window);
    Check(WindowAppId(window, pid, &cache).empty());
    std::cout << "PASS Dock window, package, shared host, browser profile and PWA identities\n";
}
} // namespace

int main() {
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    Scenario();
    CoUninitialize();
}
