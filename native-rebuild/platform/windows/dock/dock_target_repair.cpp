#include "platform/windows/dock/dock_target_repair.h"
#include "platform/windows/dock/dock_app_identity.h"
#include "platform/windows/organizer/organizer_text.h"
#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>
#include <propkey.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace lume::platform::windows::dock_sources {
namespace {
namespace fs = std::filesystem;

bool Equal(const fs::path& a, const fs::path& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool FixedPath(const fs::path& path, const wchar_t* extension = L".exe") {
    const auto& s = path.native();
    if (s.size() < 4 || s.size() >= 32768 || s[1] != L':' || s[2] != L'\\' ||
        s.find_first_of(L":/*?\"<>|", 2) != std::wstring::npos || s.find(L'\0') != std::wstring::npos ||
        !Equal(path.extension(), extension) || path.lexically_normal() != path) return false;
    for (const auto& part : path.relative_path())
        if (part.empty() || part.native().back() == L'.' || part.native().back() == L' ') return false;
    return GetDriveTypeW(path.root_path().c_str()) == DRIVE_FIXED;
}

bool Ordinary(const fs::path& path, bool directory) {
    const auto attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

bool Installed(const fs::path& candidate) {
    if (!FixedPath(candidate)) return false;
    auto path = candidate.root_path();
    for (const auto& part : candidate.parent_path().relative_path()) {
        path /= part;
        if (!Ordinary(path, true)) return false;
    }
    DWORD type = 0;
    return Ordinary(candidate, false) && GetBinaryTypeW(candidate.c_str(), &type) &&
        (type == SCS_32BIT_BINARY || type == SCS_64BIT_BINARY);
}

// App Paths can point to an entirely different installation drive. Require
// the exact product folder and relative file, not just a common executable name.
fs::path RegisteredLocation(const fs::path& old) {
    auto product = old.parent_path();
    if (Equal(product.filename(), L"bin") || Equal(product.filename(), L"Application"))
        product = product.parent_path();
    if (old.stem().native().size() < 3 || !Equal(product.filename(), old.stem())) return {};
    const auto suffix = old.lexically_relative(product.parent_path());
    const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + old.filename().native();
    for (const auto hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        std::array<wchar_t, 32768> buffer{};
        DWORD size = sizeof(buffer);
        if (RegGetValueW(hive, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                         nullptr, buffer.data(), &size) != ERROR_SUCCESS || size < sizeof(wchar_t) ||
            size % sizeof(wchar_t)) continue;
        std::wstring raw(buffer.data(), size / sizeof(wchar_t) - 1);
        if (raw.size() >= 2 && raw.front() == L'"' && raw.back() == L'"') raw = raw.substr(1, raw.size() - 2);
        const fs::path absolute(raw);
        if (!FixedPath(absolute)) continue;
        auto base = absolute;
        for (auto part = suffix.begin(); part != suffix.end(); ++part) base = base.parent_path();
        if (Equal(base / suffix, absolute) && Installed(absolute)) return absolute;
    }
    return {};
}

// Recognize explicit install version directories only, not digits embedded
// in a username, application name, workspace, drive, or executable name.
using Version = std::array<unsigned, 4>;
struct Release {
    std::wstring prefix;
    Version number{};
};
std::optional<Release> ParseRelease(const fs::path& directory) {
    const auto& name = directory.native();
    const auto start = name.find_first_of(L"0123456789");
    if (start == std::wstring::npos) return {};
    Release release{name.substr(0, start)};
    if (start && !Equal(release.prefix, L"app-") && !Equal(release.prefix, L"v")) return {};
    size_t field = 0;
    for (size_t pos = start; pos < name.size();) {
        const auto end = name.find_first_not_of(L"0123456789", pos);
        if (field == release.number.size() || end == pos) return {};
        const auto count = (end == std::wstring::npos ? name.size() : end) - pos;
        if (count > 9) return {};
        release.number[field++] = std::wcstoul(name.c_str() + pos, nullptr, 10);
        if (end == std::wstring::npos) break;
        if (name[end] != L'.' || end + 1 == name.size()) return {};
        pos = end + 1;
    }
    if (field < 2) return {};
    return release;
}

fs::path Upgrade(const fs::path& old, const fs::path& directory, const Release& previous) {
    const auto parent = directory.parent_path();
    for (const auto* name : {L"Desktop", L"Downloads", L"Documents", L"Temp", L"Programs",
                             L"Program Files", L"Program Files (x86)", L"Windows", L"System32",
                             L"Users", L"Local", L"Roaming", L"Apps", L"Tools", L"WindowsApps"})
        if (Equal(parent.filename(), name)) return {};
    if (parent == parent.root_path() || !Ordinary(parent, true)) return {};
    const auto suffix = old.lexically_relative(directory);
    fs::path selected;
    auto latest = previous.number;
    bool ambiguous = false;
    std::error_code ec;
    size_t scanned = 0;
    for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
        if (++scanned > 512) return {};
        const auto next = ParseRelease(it->path().filename());
        if (!next || !Equal(next->prefix, previous.prefix) || next->number <= previous.number ||
            next->number < latest || !Installed(it->path() / suffix)) continue;
        ambiguous = next->number == latest;
        latest = next->number;
        selected = it->path() / suffix;
    }
    return ec || ambiguous ? fs::path{} : selected;
}

// Package deployment is authoritative for WindowsApps. Never enumerate that
// directory or infer an installed package from a similarly named folder.
// An MSIX update removes the old versioned folder, and a repair or rollback
// can leave the current registration at the same or an older version, so the
// highest registered package with the same relative executable wins.
fs::path RegisteredPackageExecutable(const fs::path& old, const fs::path& directory) {
    const auto name = directory.filename().native();
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 capacity = ARRAYSIZE(family);
    if (PackageFamilyNameFromFullName(name.c_str(), &capacity, family) != ERROR_SUCCESS) return {};
    UINT32 count = 0, chars = 0;
    if (GetPackagesByPackageFamily(family, &count, nullptr, &chars, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
        !count || count > 128 || !chars || chars > 32768) return {};
    std::vector<PWSTR> packages(count);
    std::vector<wchar_t> storage(chars);
    if (GetPackagesByPackageFamily(family, &count, packages.data(), &chars, storage.data()) != ERROR_SUCCESS)
        return {};
    const auto first = name.find(L'_'), last = name.find(L'_', first + 1);
    if (first == std::wstring::npos || last == std::wstring::npos) return {};
    const auto architecture = name.substr(last + 1);
    const auto relative = old.lexically_relative(directory);
    if (relative.empty() || relative.is_absolute()) return {};
    fs::path selected;
    Version latest{};
    bool found = false, ambiguous = false;
    for (UINT32 i = 0; i < count; ++i) {
        const std::wstring full(packages[i]);
        const auto versionStart = full.find(L'_');
        if (versionStart == std::wstring::npos) continue;
        const auto versionEnd = full.find(L'_', versionStart + 1);
        if (versionEnd == std::wstring::npos || !Equal(full.substr(versionEnd + 1), architecture)) continue;
        const auto version = ParseRelease(full.substr(versionStart + 1, versionEnd - versionStart - 1));
        if (!version) continue;
        wchar_t root[32768]{};
        UINT32 length = ARRAYSIZE(root);
        if (GetPackagePathByFullName(packages[i], &length, root) != ERROR_SUCCESS) continue;
        const auto candidate = fs::path(root) / relative;
        if (!Installed(candidate)) continue;
        if (found && version->number < latest) continue;
        if (found && version->number == latest) { ambiguous = true; continue; }
        found = true;
        ambiguous = false;
        latest = version->number;
        selected = candidate;
    }
    return ambiguous ? fs::path{} : selected;
}
fs::path RegisteredPackage(const fs::path& old, const fs::path& directory) {
    return RegisteredPackageExecutable(old, directory);
}
}  // namespace

namespace {
using Microsoft::WRL::ComPtr;
using RegisteredApp = DockShortcutCache::RegisteredApp;

bool ValidId(const std::wstring& id) {
    return !id.empty() && id.size() <= APPLICATION_USER_MODEL_ID_MAX_LENGTH &&
        std::all_of(id.begin(), id.end(), [](wchar_t c) {
            return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
                   c == L'.' || c == L'_' || c == L'-' || c == L'!';
        });
}
bool Missing(const fs::path& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

// Inspect the pin's own launch contract while the link exists. Neither an
// arbitrary argument nor a profile-specific ID can be represented by a bare EXE.
RegisteredApp LinkIdentity(const fs::path& path) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    ComPtr<IShellLinkDataList> data;
    DWORD flags = 0;
    int show = 0;
    if (!Ordinary(path, false) ||
        FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(path.c_str(), STGM_READ)) ||
        FAILED(link.As(&data)) || FAILED(data->GetFlags(&flags)) ||
        (flags & (SLDF_RUNAS_USER | SLDF_HAS_DARWINID)) ||
        FAILED(link->GetShowCmd(&show)) || show != SW_SHOWNORMAL) return {};
    wchar_t target[4096]{}, args[1024]{}, directory[4096]{};
    if (FAILED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) ||
        FAILED(link->GetArguments(args, ARRAYSIZE(args))) ||
        FAILED(link->GetWorkingDirectory(directory, ARRAYSIZE(directory)))) return {};
    const auto appId = OrganizerWide(dock_identity::ShortcutAppId(link.Get()));
    if (!*target) return !*args && !*directory && ValidId(appId) ? RegisteredApp{appId, {}} : RegisteredApp{};
    const fs::path executable(target);
    if (!FixedPath(executable) || wcslen(target) == ARRAYSIZE(target)-1 ||
        (*directory && !Equal(executable.parent_path(), directory))) return {};
    if (Equal(executable.filename(), L"explorer.exe") && ValidId(appId) &&
        Equal(args, L"shell:AppsFolder\\" + appId)) return {appId, {}};
    if (*args || dock_identity::SharedHost(target) || (!appId.empty() && !ValidId(appId))) return {};
    return {appId, target};
}

std::wstring Property(IShellItem2* item, REFPROPERTYKEY key) {
    PWSTR text = nullptr;
    const HRESULT hr = item->GetString(key, &text);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> value(text, CoTaskMemFree);
    return SUCCEEDED(hr) && text ? text : L"";
}

// A full enumeration is required to reject two registrations for one file.
// On timeout or error, never select from a partial set.
std::vector<RegisteredApp> RegisteredApps() {
    const auto deadline = GetTickCount64() + 450;
    ComPtr<IShellItem> folder;
    ComPtr<IEnumShellItems> entries;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) ||
        FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&entries)))) return {};
    std::vector<RegisteredApp> apps;
    for (unsigned scanned = 0; scanned < 4096 && GetTickCount64() < deadline; ++scanned) {
        ComPtr<IShellItem> raw;
        const auto status = entries->Next(1, &raw, nullptr);
        if (status == S_FALSE) return apps;
        ComPtr<IShellItem2> item;
        if (status != S_OK || !raw || FAILED(raw.As(&item))) return {};
        auto id = Property(item.Get(), PKEY_AppUserModel_ID);
        if (!ValidId(id) || !Property(item.Get(), PKEY_Link_Arguments).empty()) continue;
        apps.push_back({std::move(id), Property(item.Get(), PKEY_Link_TargetParsingPath)});
    }
    return {};
}

// A bare versioned WindowsApps EXE is not a durable activation target for an
// MSIX app: launching it directly can fail and its windows carry an AUMID that
// never matches the pin, creating a duplicate running entry. Resolve the
// current package to its single visible AppsFolder AUMID when unambiguous.
std::wstring RegisteredPackageAppId(const fs::path& old, const fs::path& directory) {
    const auto executable = RegisteredPackageExecutable(old, directory);
    if (executable.empty()) return {};
    std::wstring selected;
    for (const auto& app : RegisteredApps()) {
        if (!ValidId(app.appId) || app.executable.empty() || !Equal(app.executable, executable)) continue;
        if (!selected.empty() && !Equal(selected, app.appId)) return {};
        selected = app.appId;
    }
    return selected;
}

std::wstring Replacement(const fs::path& old) {
    if (!FixedPath(old) || GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES) return {};
    const auto error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return {};
    for (const auto* host : {L"update", L"updater", L"setup", L"uninstall", L"cmd", L"rundll32",
                             L"powershell", L"explorer", L"chrome", L"msedge", L"firefox", L"brave"})
        if (Equal(old.stem(), host)) return {};
    for (auto dir = old.parent_path(); dir != old.root_path(); dir = dir.parent_path())
        if (Equal(dir.parent_path().filename(), L"WindowsApps")) {
            if (const auto id = RegisteredPackageAppId(old, dir); !id.empty())
                return L"shell:AppsFolder\\" + id;
            return RegisteredPackage(old, dir).native();
        }
    auto dir = old.parent_path();
    for (int depth = 0; depth < 3 && dir != old.root_path(); ++depth, dir = dir.parent_path()) {
        if (const auto release = ParseRelease(dir.filename())) return Upgrade(old, dir, *release).native();
    }
    return RegisteredLocation(old).native();
}
}  // namespace

std::string RepairDockTarget(const std::string& pinnedPath) {
    const auto candidate = Replacement(OrganizerWide(pinnedPath));
    if (candidate.empty()) return pinnedPath;
    const auto utf8 = OrganizerUtf8(candidate);
    return utf8.empty() ? pinnedPath : utf8;
}

DockShortcutCache::DockShortcutCache() : catalog_(RegisteredApps) {}
DockShortcutCache::DockShortcutCache(Catalog catalog) : catalog_(std::move(catalog)) {}

void DockShortcutCache::Refresh(const std::vector<std::string>& pins) {
    decltype(links_) next;
    for (const auto& pin : pins) {
        const fs::path path(OrganizerWide(pin));
        if (!FixedPath(path, L".lnk")) continue;
        const auto key = OrganizerPathKey(pin);
        if (Missing(path)) {
            if (const auto known = links_.find(key); known != links_.end()) next.emplace(*known);
            continue;
        }
        auto entry = LinkIdentity(path);
        if (!entry.appId.empty() || !entry.executable.empty()) next.emplace(key, std::move(entry));
    }
    links_.swap(next);
}

std::string DockShortcutCache::LaunchPath(const std::string& pin) const {
    const fs::path path(OrganizerWide(pin));
    if (!FixedPath(path, L".lnk") || !Missing(path)) return pin;
    const auto found = links_.find(OrganizerPathKey(pin));
    if (found == links_.end() || !catalog_) return {};
    const auto& known = found->second;
    std::wstring selected;
    for (const auto& app : catalog_()) {
        if (!ValidId(app.appId)) continue;
        if (!known.appId.empty() && !Equal(known.appId, app.appId)) continue;
        if (!known.executable.empty() && (!Equal(known.executable, app.executable) ||
            dock_identity::SharedHost(app.executable) || !Installed(app.executable))) continue;
        if (!selected.empty()) return {};
        selected = app.appId;
    }
    if (!Missing(path)) return pin;
    return selected.empty() ? std::string{} : OrganizerUtf8(L"shell:AppsFolder\\" + selected);
}
}
