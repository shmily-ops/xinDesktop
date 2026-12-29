#include "platform/windows/dock/dock_app_identity.h"
#include "platform/windows/organizer/organizer_text.h"
#include <appmodel.h>
#include <shlobj.h>
#include <propkey.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>

namespace lume::platform::windows::dock_identity {
namespace {
using Microsoft::WRL::ComPtr;
using View = std::wstring_view;

std::wstring Property(IPropertyStore* source, REFPROPERTYKEY key) {
    struct Value : PROPVARIANT {
        Value() : PROPVARIANT{} {}
        ~Value() { PropVariantClear(this); }
    } value;
    if (!source || source->GetValue(key, &value) != S_OK) return {};
    if (value.vt == VT_LPWSTR && value.pwszVal) return value.pwszVal;
    if (value.vt == VT_BSTR && value.bstrVal) return {value.bstrVal, SysStringLen(value.bstrVal)};
    return {};
}
std::string Key(View value) {
    if (value.empty() || value.size() > APPLICATION_USER_MODEL_ID_MAX_LENGTH ||
        value.find_first_of(L"\\/:\"") != value.npos ||
        std::any_of(value.begin(), value.end(), [](wchar_t c) { return c <= L' '; })) return {};
    return OrganizerPathKey(OrganizerUtf8(value));
}
std::string PackageKey(DWORD pid) {
    std::unique_ptr<void, decltype(&CloseHandle)> process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    wchar_t value[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
    UINT32 size = ARRAYSIZE(value);
    if (!process || GetApplicationUserModelId(process.get(), &size, value) != ERROR_SUCCESS) return {};
    return Key(value);
}
View Base(View path) { return path.substr(path.find_last_of(L"/\\") + 1); }
bool Equal(View a, View b) {
    return a.size() == b.size() && _wcsnicmp(a.data(), b.data(), b.size()) == 0;
}
bool Browser(View name) {
    for (const auto* exe : {L"chrome.exe", L"chrome_proxy.exe", L"msedge.exe", L"msedge_proxy.exe",
            L"brave.exe", L"brave_proxy.exe", L"vivaldi.exe", L"opera.exe", L"opera_gx.exe", L"firefox.exe",
            L"chromium.exe", L"arc.exe", L"thorium.exe", L"browser.exe", L"yandex.exe"})
        if (Equal(name, exe)) return true;
    return false;
}
std::string AppsFolder(View path) {
    for (const auto prefix : {View(L"shell:AppsFolder\\"), View(L"::{4234d49b-0245-4df3-b780-3893943456e1}\\")})
        if (Equal(path.substr(0, prefix.size()), prefix)) return Key(path.substr(prefix.size()));
    return {};
}
bool Chrome(const std::string& id) {
    return (id == "chrome" || id.compare(0, 7, "chrome.") == 0) &&
           id.find("._crx_") == id.npos && id.find("._app_") == id.npos && id.find('!') == id.npos;
}
// Chrome may give a shortcut a generic ID and a profile window a suffixed
// one. Only a matching full profile resource can bridge those IDs. Keep the
// path local; the opaque key is for in-memory comparison, never launching.
std::string ProfileKey(View resource, View requested = {}) {
    const auto comma = resource.rfind(L',');
    if (comma != resource.npos && comma > resource.find_last_of(L"\\/")) resource = resource.substr(0, comma);
    if (resource.size() > 2 && resource.front() == L'"' && resource.back() == L'"')
        resource = resource.substr(1, resource.size() - 2);
    if (resource.size() < 4 || resource[1] != L':' || (resource[2] != L'\\' && resource[2] != L'/') ||
        !Equal(Base(resource), L"Google Profile.ico")) return {};
    const auto folder = resource.substr(0, resource.find_last_of(L"/\\"));
    if (!requested.empty() && !Equal(Base(folder), requested)) return {};
    auto normalized = OrganizerPathKey(OrganizerUtf8(resource));
    if (normalized.empty()) return {};
    std::replace(normalized.begin(), normalized.end(), '/', '\\');
    return "profile:" + std::to_string(std::hash<std::string>{}(normalized));
}

// Inspect only the link's own switches. Never inspect a running process's
// command line or use an address, document, or arbitrary argument as a key.
std::string BrowserLink(IShellLinkW& link, View name, const std::string& id, const wchar_t* args) {
    int count = 0;
    const auto argv = CommandLineToArgvW((std::wstring(L"link ") + args).c_str(), &count);
    if (!argv) return {};
    std::unique_ptr<void, decltype(&LocalFree)> release(argv, LocalFree);
    View profile, app;
    constexpr View profileFlag = L"--profile-directory=", appFlag = L"--app-id=";
    for (int i = 1; i < count; ++i) {
        const View arg(argv[i]);
        if (profile.empty() && arg.size() > profileFlag.size() && arg.substr(0, profileFlag.size()) == profileFlag)
            profile = arg.substr(profileFlag.size());
        else if (app.empty() && arg.size() > appFlag.size() && arg.substr(0, appFlag.size()) == appFlag)
            app = arg.substr(appFlag.size());
        else return {};
    }
    if (app.empty() && Equal(name, L"chrome.exe") && (Chrome(id) || id.empty())) {
        wchar_t resource[MAX_PATH * 4]{};
        int index = 0;
        if (SUCCEEDED(link.GetIconLocation(resource, ARRAYSIZE(resource), &index))) {
            auto key = ProfileKey(resource, profile);
            if (!key.empty()) return key;
        }
    }
    if (!*args) return id;
    if (id.empty()) return {};
    if (!profile.empty() && !Equal(profile, L"Default")) {
        std::wstring token(profile);
        token.erase(std::remove(token.begin(), token.end(), L' '), token.end());
        const auto suffix = "." + Key(token);
        if (suffix.size() == 1 || id.size() <= suffix.size() ||
            id.compare(id.size() - suffix.size(), suffix.size(), suffix)) return {};
    } else if (app.empty()) return {};
    if (app.empty()) return id.find("._crx_") == id.npos && id.find("._app_") == id.npos ? id : std::string{};
    const auto token = Key(app);
    if (token.size() != 32 || token.find_first_not_of("abcdefghijklmnop") != token.npos) return {};
    for (const auto* prefix : {"._crx_", "._app_"}) {
        const auto part = prefix + token;
        const auto at = id.find(part);
        if (at != id.npos && (at + part.size() == id.size() || id[at + part.size()] == '.')) return id;
    }
    return {};
}
} // namespace

std::string WindowAppId(HWND window, DWORD pid, std::map<DWORD, std::string>* processIds) {
    DWORD actual = 0;
    if (!window || !pid || !GetWindowThreadProcessId(window, &actual) || pid != actual) return {};
    ComPtr<IPropertyStore> properties;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&properties)))) {
        auto id = Key(Property(properties.Get(), PKEY_AppUserModel_ID));
        if (Chrome(id)) {
            auto profile = ProfileKey(Property(properties.Get(), PKEY_AppUserModel_RelaunchIconResource));
            if (!profile.empty()) return profile;
        }
        if (!id.empty()) return id;
    }
    if (!processIds) return PackageKey(pid);
    auto [entry, fresh] = processIds->try_emplace(pid);
    if (fresh) entry->second = PackageKey(pid);
    return entry->second;
}

bool SharedHost(const std::wstring& exe) {
    const auto name = Base(exe);
    if (Browser(name)) return true;
    View path(exe);
    while (true) {
        const auto slash = path.find_first_of(L"/\\");
        if (slash == path.npos) break;
        if (Equal(path.substr(0, slash), L"WindowsApps")) return true;
        path.remove_prefix(slash + 1);
    }
    for (const auto* host : {L"explorer.exe", L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"wscript.exe",
            L"cscript.exe", L"rundll32.exe", L"mshta.exe", L"mmc.exe", L"wt.exe", L"windowsterminal.exe",
            L"javaw.exe", L"java.exe", L"pythonw.exe", L"python.exe", L"applicationframehost.exe",
            L"msedgewebview2.exe", L"electron.exe", L"dotnet.exe", L"node.exe"})
        if (Equal(name, host)) return true;
    return false;
}

bool RequiresShortcut(IShellLinkW* loaded, const wchar_t* target) {
    if (!loaded || !target || !*target) return true;
    if (!SharedHost(target)) return false;
    wchar_t args[1024]{};
    return FAILED(loaded->GetArguments(args, ARRAYSIZE(args))) || *args;
}

std::string ShortcutAppId(IShellLinkW* loaded) {
    if (!loaded) return {};
    ComPtr<IPropertyStore> properties;
    loaded->QueryInterface(IID_PPV_ARGS(&properties));
    const auto id = Key(Property(properties.Get(), PKEY_AppUserModel_ID));
    wchar_t target[MAX_PATH * 4]{};
    if (SUCCEEDED(loaded->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) && *target) {
        if (!SharedHost(target)) return id;
        wchar_t args[4096]{};
        if (FAILED(loaded->GetArguments(args, ARRAYSIZE(args))) || wcslen(args) >= ARRAYSIZE(args) - 1) return {};
        const auto name = Base(target);
        if (Browser(name)) return BrowserLink(*loaded, name, id, args);
        if (!*args) return id;
        return Equal(name, L"explorer.exe") ? AppsFolder(args) : std::string{};
    }
    if (!id.empty()) return id;
    // A packaged application link may refer solely to an AppsFolder PIDL.
    PIDLIST_ABSOLUTE pidl = nullptr;
    PWSTR path = nullptr;
    std::string result;
    if (SUCCEEDED(loaded->GetIDList(&pidl)) && pidl &&
        SUCCEEDED(SHGetNameFromIDList(pidl, SIGDN_DESKTOPABSOLUTEPARSING, &path)) && path)
        result = AppsFolder(path);
    CoTaskMemFree(path);
    CoTaskMemFree(pidl);
    return result;
}

std::string ShortcutAppId(const std::string& path) {
    const auto wide = OrganizerWide(path);
    if (wide.size() < 5 || !Equal(View(wide).substr(wide.size() - 4), L".lnk")) return AppsFolder(wide);
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(wide.c_str(), STGM_READ))) return {};
    return ShortcutAppId(link.Get());
}
} // namespace lume::platform::windows::dock_identity
