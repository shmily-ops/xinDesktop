#include "apps/settings-shell/user_storage.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace lume::remake {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Files = platform::windows::LocalSettingsFileStore;

std::wstring UserId() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    alignas(TOKEN_USER) unsigned char buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size = 0;
    const auto ok = GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size);
    CloseHandle(token);
    LPWSTR value = nullptr;
    if (!ok || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &value)) return {};
    std::wstring result(value);
    LocalFree(value);
    return result;
}

bool Same(const fs::path& a, const fs::path& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
bool Under(const fs::path& path, const fs::path& parent) {
    if (parent.empty()) return false;
    auto it = path.begin();
    for (const auto& part : parent) {
        if (it == path.end() || !Same(*it, part)) return false;
        ++it;
    }
    return true;
}
bool Overlap(const fs::path& a, const fs::path& b) { return Under(a,b) || Under(b,a); }

// Never walk a junction into another user's profile, or into the source itself.
bool SafeFolder(const fs::path& path) {
    if (!path.is_absolute() || path.native().find(L'\0') != std::wstring::npos) return false;
    for (auto p = path; p != p.root_path(); p = p.parent_path()) {
        const auto attributes = GetFileAttributesW(p.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
bool PrivateFolder(const fs::path& path, const std::wstring& sid) {
    const auto acl = L"O:" + sid + L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;" + sid + L")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
        return false;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const auto ok = CreateDirectoryW(path.c_str(), &attributes);
    LocalFree(descriptor);
    return ok != FALSE;
}
const wchar_t* StoreName(bool wallpaper) { return wallpaper ? L"Wallpapers" : L"Data"; }
// The original picker accepted arbitrary folder names, even the same folder
// for both stores. Never use its loose files as the new shell's writable store.
fs::path PrivatePath(bool wallpaper, const fs::path& folder, const std::wstring& sid) {
    if (Same(folder.filename(),StoreName(wallpaper))) return folder / sid;
    return folder / (std::wstring(L"Lume-") + StoreName(wallpaper) + L"-" + sid);
}
bool Owned(const fs::path& path, const std::wstring& sid, bool wallpaper) {
    if (!SafeFolder(path) || !Same(path,PrivatePath(wallpaper,path.parent_path(),sid))) return false;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PSID owner = nullptr;
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
            &owner, nullptr, nullptr, nullptr, &descriptor) != ERROR_SUCCESS) return false;
    LPWSTR actual = nullptr;
    const bool ok = owner && ConvertSidToStringSidW(owner, &actual) && actual == sid;
    if (actual) LocalFree(actual);
    LocalFree(descriptor);
    return ok;
}
std::wstring Unique() {
    return L".lume-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
}
bool Writable(const fs::path& path) {
    const auto file = path / Unique();
    const auto handle = CreateFileW(file.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                   FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    CloseHandle(handle);
    return true;
}
bool PrepareParent(const fs::path& path) {
    if (!SafeFolder(path.parent_path().parent_path())) return false;
    std::error_code ec;
    fs::create_directory(path.parent_path(), ec);
    return !ec && SafeFolder(path.parent_path());
}
bool Available(const fs::path& target, const std::wstring& user, bool wallpaper) {
    if (!PrepareParent(target)) return false;
    std::error_code ec;
    if (fs::exists(target,ec)) return Owned(target,user,wallpaper) && Writable(target);
    if (ec) return false;
    const auto probe = target.parent_path() / Unique();
    return PrivateFolder(probe,user) && RemoveDirectoryW(probe.c_str());
}

bool SameBytes(const fs::path& source, const fs::path& target) {
    std::ifstream original(source,std::ios::binary), copy(target,std::ios::binary);
    if (!original || !copy) return false;
    char left[32768], right[32768];
    do {
        original.read(left,sizeof(left));
        copy.read(right,sizeof(right));
        if (original.gcount()!=copy.gcount() ||
            std::memcmp(left,right,static_cast<size_t>(original.gcount()))!=0) return false;
    } while (original && copy);
    return original.eof() && copy.eof() && !original.bad() && !copy.bad();
}

// Files are retired only after publication and the durable selection switch.
// This list never includes unrelated files in a user-selected parent.
struct Transfer {
    std::vector<fs::path> files, directories;
    fs::path stage;
    void Clean(const fs::path& path, const fs::path& published = {}) const noexcept {
        try {
            if (!SafeFolder(path)) return;
            for (const auto& file : files) {
                const auto full = path / file;
                if (!SafeFolder(full.parent_path())) continue;
                // An external writer may have edited a file since staging.
                // Only retire source files still identical to the live copy.
                if (!published.empty() && !SameBytes(full,published / file)) continue;
                DeleteFileW(full.c_str());
            }
            for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
                const auto full = path / *it;
                if (SafeFolder(full)) RemoveDirectoryW(full.c_str());
            }
            RemoveDirectoryW(path.c_str());
        } catch (...) {} // Keep any leftover copy; never remove an unknown tree.
    }
    ~Transfer() { if (!stage.empty()) Clean(stage); }
    void Copy(const fs::path& source, const fs::path& target, const std::wstring& user,
              bool preview, bool wallpaper) {
        if (!SafeFolder(source) || Overlap(source,target)) throw std::runtime_error("storage-source");
        const auto temp = target.parent_path() / Unique();
        if (!PrivateFolder(temp, user)) throw std::runtime_error("storage-staging");
        stage = temp;
        for (fs::recursive_directory_iterator it(source), end; it != end; ++it) {
            const auto& file = it->path();
            const auto name = file.filename();
            if (preview && it.depth() == 0 &&
                (wallpaper ? Same(name,L"frames") :
                    (Same(name,L"Wallpapers") || Same(name,L"native-taskbar-runtime") ||
                     Same(name,L"Cursors") || Same(name,L"account-storage.json")))) {
                it.disable_recursion_pending();
                continue;
            }
            const auto attr = GetFileAttributesW(file.c_str());
            if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT))
                throw std::runtime_error("storage-link");
            auto relative = file.lexically_relative(source);
            if (attr & FILE_ATTRIBUTE_DIRECTORY) {
                directories.push_back(relative);
                if (!fs::create_directory(stage / relative)) throw std::runtime_error("storage-directory");
            } else {
                files.push_back(relative);
                if (!it->is_regular_file() || !fs::copy_file(file,stage / relative) ||
                    fs::file_size(file) != fs::file_size(stage / relative))
                    throw std::runtime_error("storage-copy");
            }
        }
        if (!MoveFileExW(stage.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("storage-publish");
        stage = target;
    }
};
} // namespace

fs::path UserStorage::Target(bool wallpaper, const fs::path& parent) const {
    return (parent / StoreName(wallpaper) / user_).lexically_normal();
}
fs::path UserStorage::Record(bool wallpaper) const {
    return local_ / (wallpaper ? L"wallpaper-location-v1.json" : L"data-location-v1.json");
}
bool UserStorage::Save(bool wallpaper, const Store& store) const {
    const auto file = Record(wallpaper);
    const auto pending = local_ / Unique();
    const auto value = Json{{"version",1},{"active",store.active.u8string()},{"custom",store.custom},
        {"pending",store.pending.u8string()},{"pendingDefault",store.pendingDefault}}.dump();
    Files io;
    if (fs::exists(pending) || !io.Write(pending.u8string(),value)) return false;
    if (io.Rename(pending.u8string(),file.u8string())) return true;
    io.Remove(pending.u8string());
    return false;
}

bool UserStorage::Open(bool wallpaper, bool importPreview, const OriginalLocation& original) {
    auto& store = stores_[wallpaper];
    const auto file = Record(wallpaper);
    auto destination = Target(wallpaper,program_);
    if (fs::exists(file)) {
        std::string bytes;
        if (!Files{}.ReadBounded(file.u8string(),65536,bytes)) return false;
        const auto data = Json::parse(bytes);
        if (data.at("version") != 1) return false;
        // The first installation-relative build saved only "active".
        store.active = fs::u8path(data.at("active").get<std::string>());
        store.custom = data.value("custom",false);
        store.pending = fs::u8path(data.value("pending",std::string{}));
        store.pendingDefault = data.value("pendingDefault",false);
        const auto valid = [&](const fs::path& path) {
            return path.is_absolute() && Same(path,Target(wallpaper,path.parent_path().parent_path()));
        };
        std::error_code missingError;
        const bool automaticMissing = !store.custom && store.pending.empty() && valid(store.active) &&
            !fs::exists(store.active, missingError) && !missingError;
        if (automaticMissing) {
            // An automatic store lives beside the executable. Removing the
            // installation folder (e.g. before reinstalling to the same path)
            // leaves this record pointing at a folder that no longer exists.
            // Recreate it from the preview instead of refusing to start.
            store = {};
        } else if ((!store.custom && !valid(store.active)) || !Owned(store.active,user_,wallpaper) ||
                   !Writable(store.active)) return false;
        if (!store.pending.empty()) {
            if (!valid(store.pending)) return false;
            if (!store.pendingDefault) destination = store.pending;
        } else if (store.custom) return true;
        if (Same(store.active,destination)) {
            if (store.pending.empty()) return true;
            store.custom = !store.pendingDefault;
            store.pendingDefault = false;
            store.pending.clear();
            return Save(wallpaper,store);
        }
    }

    const bool first = store.active.empty();
    const auto preview = wallpaper ? local_ / L"Settings" / L"Wallpapers" : local_ / L"Settings";
    const auto source = first ? preview : store.active;
    try {
        bool inherited = false;
        if (first && original) {
            const auto choice = original(wallpaper);
            if (!choice) throw std::runtime_error("storage-lookup");
            if (!choice->empty()) {
                auto folder = choice->lexically_normal();
                if (!folder.has_filename() && folder != folder.root_path()) folder = folder.parent_path();
                // Never create a missing old root: it may be a disconnected volume.
                if (!SafeFolder(folder) || !fs::is_directory(folder)) throw std::runtime_error("storage-offline");
                destination = PrivatePath(wallpaper,folder,user_);
                inherited = true;
            }
        }
        if (first && !inherited && !Available(destination,user_,wallpaper)) destination = Target(wallpaper,local_);
        if ((!inherited && !PrepareParent(destination)) || Overlap(source,destination) ||
            (wallpaper && Overlap(destination,stores_[0].active))) throw std::runtime_error("storage-target");
        Transfer transfer;
        if (fs::exists(destination)) {
            if (!Owned(destination,user_,wallpaper) || !Writable(destination)) throw std::runtime_error("storage-owner");
            if (!first) {
                if (!fs::is_empty(destination) || !RemoveDirectoryW(destination.c_str()))
                    throw std::runtime_error("storage-conflict");
            }
        }
        if (!fs::exists(destination)) {
            if (!first || (importPreview && fs::exists(preview)))
                transfer.Copy(source,destination,user_,first,wallpaper);
            else if (!PrivateFolder(destination,user_)) throw std::runtime_error("storage-create");
        }
        if (!Owned(destination,user_,wallpaper) || !Writable(destination)) throw std::runtime_error("storage-write");
        Store selected;
        selected.active = destination;
        selected.custom = inherited || (!store.pending.empty() && !store.pendingDefault);
        if (!Save(wallpaper,selected)) throw std::runtime_error("storage-save");
        transfer.stage.clear();
        store = std::move(selected);
        if (!first) transfer.Clean(source,destination);
        return true;
    } catch (...) {
        if (first) {
            // A failed preview transfer must not replace a working library with
            // an empty directory. Retry next launch before opening the stores.
            if (importPreview && SafeFolder(local_)) {
                fs::create_directories(preview);
                if (!SafeFolder(preview) || !Writable(preview)) return false;
                store.active = preview;
                store.failed = true;
                return true;
            }
            return false;
        }
        store.failed = true;
        return true;
    }
}
bool UserStorage::Initialize(const fs::path& program, const fs::path& localRoot, bool importPreview,
                             const OriginalLocation& original) noexcept {
    try {
        stores_ = {};
        program_ = program.lexically_normal();
        local_ = localRoot.lexically_normal();
        user_ = UserId();
        if (user_.empty() || !program_.is_absolute() || !local_.is_absolute()) return false;
        fs::create_directories(local_);
        return SafeFolder(local_) && Open(false,importPreview,original) && Open(true,importPreview,original);
    } catch (...) { return false; }
}
bool UserStorage::SetDirectory(bool wallpaper, const fs::path& parent) noexcept {
    try {
        auto next = stores_[wallpaper];
        if (!Owned(next.active,user_,wallpaper) || !SafeFolder(parent)) return false;
        const auto target = Target(wallpaper,parent);
        const auto& other = stores_[!wallpaper];
        const bool automatic = Same(target,Target(wallpaper,program_));
        if (Same(target,next.active) || (next.custom && Same(parent,next.active.parent_path()))) {
            next.pending.clear();
            if (Same(target,next.active)) next.custom = !automatic;
        } else {
            if (Overlap(target,next.active) || Overlap(target,other.active) || Overlap(target,other.pending) ||
                !Available(target,user_,wallpaper) || (fs::exists(target) && !fs::is_empty(target))) return false;
            next.pending = target;
        }
        next.pendingDefault = automatic && !next.pending.empty();
        next.failed = false;
        if (!Save(wallpaper,next)) return false;
        stores_[wallpaper] = std::move(next);
        return true;
    } catch (...) { return false; }
}
} // namespace lume::remake
