#include "platform/windows/account/credentials.h"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
namespace lume::platform::windows::account {
using namespace lume::account;
namespace {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
// Only the avatar envelope needs room for binary data in addition to the
// bounded metadata and DPAPI overhead. All other account files keep their caps.
constexpr std::size_t AvatarHeaderLimit = 32768;
constexpr std::size_t AvatarEnvelopeLimit = MaxAvatarBytes + 64 * 1024;
struct WipeBuffer {
    void* data;
    std::size_t size;
    ~WipeBuffer() { SecureZeroMemory(data, size); }
};
bool ValidDisplayAvatar(std::string_view url, std::size_t size, std::int64_t savedAt) {
    return size && size <= MaxAvatarBytes && savedAt > 0 && ValidTarget(Target::AvatarGet, "GET", url, false);
}
void Valid(const Credentials& c) {
    if (c.refreshToken.empty() || c.refreshToken.size() > 16384 || c.subject.empty() || c.subject.size() > 512 ||
        c.nonce.empty() || c.nonce.size() > 256) throw Failure(Error::CredentialCorrupt);
}
bool ValidAccess(const Credentials& credentials, const CachedAccess& access) {
    return !access.token.empty() && access.token.size() <= 16384 && access.token != credentials.refreshToken &&
        access.token.find_first_of("\r\n") == std::string::npos && access.token.find('\0') == std::string::npos &&
        access.savedAt > 0 && access.expiresAt > access.savedAt;
}
bool ValidDisplayName(const Credentials& credentials, std::string_view name) {
    if (name.empty() || name.size() > 3 * 256 || name == credentials.refreshToken || name == credentials.nonce) return false;
    const auto text = Wide(name); // Strict UTF-8, counting supplementary characters as two UTF-16 units.
    return text.size() <= 256 && std::none_of(text.begin(), text.end(), [](wchar_t c) {
        return c < 32 || (c >= 127 && c <= 159) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069);
    });
}
}
DpapiCredentials::DpapiCredentials(std::string directory) {
    if (directory.empty()) throw Failure(Error::Storage);
    root_ = std::filesystem::absolute(std::filesystem::path(Wide(directory))).lexically_normal();
    auto name = root_.wstring();
    CharLowerBuffW(name.data(), static_cast<DWORD>(name.size()));
    entropy_ = Digest("Lume.Account.v1|" + Utf8(name));
}
Bytes DpapiCredentials::Protect(std::string_view input, bool decrypt, std::size_t limit) {
    if (input.size() > limit) throw Failure(decrypt ? Error::CredentialCorrupt : Error::Storage);
    DATA_BLOB source{static_cast<DWORD>(input.size()), reinterpret_cast<BYTE*>(const_cast<char*>(input.data()))};
    DATA_BLOB entropy{static_cast<DWORD>(entropy_.size()), entropy_.data()}, output{};
    const auto success = decrypt
        ? CryptUnprotectData(&source, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)
        : CryptProtectData(&source, L"Lume account credentials", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (!success) throw Failure(decrypt ? Error::CredentialCorrupt : Error::Storage);
    Bytes bytes(output.pbData, output.pbData + output.cbData);
    SecureZeroMemory(output.pbData, output.cbData); LocalFree(output.pbData);
    return bytes;
}
std::optional<std::string> DpapiCredentials::Read(const std::filesystem::path& path, std::size_t limit) {
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return {};
        throw Failure(Error::Storage);
    }
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    if (!GetFileInformationByHandle(file.value, &info) || !GetFileSizeEx(file.value, &size))
        throw Failure(Error::Storage);
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || size.QuadPart <= 0 ||
        static_cast<std::uint64_t>(size.QuadPart) > limit)
        throw Failure(Error::CredentialCorrupt);
    std::string data(static_cast<std::size_t>(size.QuadPart), '\0'); DWORD read = 0;
    if (!ReadFile(file.value, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size())
        throw Failure(Error::Storage);
    return data;
}
void DpapiCredentials::AtomicWrite(const std::filesystem::path& path, std::string_view data) {
    std::error_code error;
    std::filesystem::create_directories(root_, error);
    if (error) throw Failure(Error::Storage);
    auto temp = path; temp += "." + Base64(RandomBytes(12)) + ".tmp";
    try {
        {
            Handle file{CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY, nullptr)};
            DWORD wrote = 0;
            if (file.value == INVALID_HANDLE_VALUE ||
                !WriteFile(file.value, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr) ||
                wrote != data.size() || !FlushFileBuffers(file.value)) throw Failure(Error::Storage);
        }
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) throw Failure(Error::Storage);
    } catch (...) { DeleteFileW(temp.c_str()); throw Failure(Error::Storage); }
}
std::optional<Credentials> DpapiCredentials::Load() {
    std::lock_guard lock(mutex_);
    auto data = Read(root_ / L"account.credentials");
    if (!data) return {};
    return DecodeCredentials(*data);
}
Json DpapiCredentials::Decode(std::string_view encrypted) {
    auto plain = Protect(encrypted, true);
    try {
        auto j = StrictJson(std::string_view(reinterpret_cast<char*>(plain.data()), plain.size()), 32768);
        SecureZeroMemory(plain.data(), plain.size());
        return j;
    } catch (...) { SecureZeroMemory(plain.data(), plain.size()); throw Failure(Error::CredentialCorrupt); }
}
Credentials DpapiCredentials::DecodeCredentials(std::string_view encrypted) {
    try {
        auto j = Decode(encrypted);
        if (!j.is_object() || j.size() != 4 || j.value("version", 0) != 1) throw Failure(Error::CredentialCorrupt);
        Credentials credentials{j.at("refreshToken").get<std::string>(), j.at("subject").get<std::string>(), j.at("nonce").get<std::string>()};
        Valid(credentials); return credentials;
    } catch (...) { throw Failure(Error::CredentialCorrupt); }
}
void DpapiCredentials::Save(const Credentials& c) {
    std::lock_guard lock(mutex_);
    Valid(c);
    WriteProtected(root_ / L"account.credentials",
        Json{{"version", 1}, {"refreshToken", c.refreshToken}, {"subject", c.subject}, {"nonce", c.nonce}});
}
void DpapiCredentials::WriteProtected(const std::filesystem::path& path, const Json& value) {
    auto plain = value.dump();
    Bytes encrypted;
    try { encrypted = Protect(plain, false); }
    catch (...) { SecureZeroMemory(plain.data(), plain.size()); throw; }
    SecureZeroMemory(plain.data(), plain.size());
    AtomicWrite(path, std::string_view(reinterpret_cast<char*>(encrypted.data()), encrypted.size()));
}
std::optional<std::string> DpapiCredentials::MatchingEnvelope(const Credentials& expected) {
    // Caller holds mutex_. Recheck the actual primary, even for display-only reads.
    auto data = Read(root_ / L"account.credentials");
    if (!data) return {};
    auto current = DecodeCredentials(*data);
    const bool matches = current.subject == expected.subject && current.nonce == expected.nonce &&
        current.refreshToken == expected.refreshToken;
    SecureZeroMemory(current.refreshToken.data(), current.refreshToken.size());
    SecureZeroMemory(current.nonce.data(), current.nonce.size());
    if (!matches) return {};
    return data;
}
std::string DpapiCredentials::AccessBinding(const Credentials& expected) {
    // Access is tied to the exact envelope; only display hints may survive token rotation.
    const auto data = MatchingEnvelope(expected);
    return data ? Base64(Digest(*data)) : std::string{};
}
std::optional<CachedAccess> DpapiCredentials::LoadAccess(const Credentials& c) {
    try {
        std::lock_guard lock(mutex_);
        const auto data = Read(root_ / L"account.session");
        if (!data) return {};
        const auto binding = AccessBinding(c);
        if (binding.empty()) return {};
        const auto j = Decode(*data);
        if (!j.is_object() || j.size() != 8 || j.at("version") != 1 || j.at("issuer") != Issuer ||
            j.at("clientId") != ClientId || j.at("subject") != c.subject || j.at("credentialsSha256") != binding ||
            !j.at("savedAt").is_number_integer() || !j.at("expiresAt").is_number_integer()) return {};
        CachedAccess cached{j.at("token").get<std::string>(), j.at("savedAt").get<std::int64_t>(),
            j.at("expiresAt").get<std::int64_t>()};
        if (!ValidAccess(c, cached)) return {};
        return cached;
    } catch (...) { return {}; } // The refresh credential remains authoritative.
}
void DpapiCredentials::SaveAccess(const Credentials& c, const CachedAccess& access) {
    if (!ValidAccess(c, access)) return;
    try {
        std::lock_guard lock(mutex_);
        const auto binding = AccessBinding(c);
        if (binding.empty()) return;
        // Protect() already binds both files to the Windows user and storage directory.
        WriteProtected(root_ / L"account.session", Json{{"version", 1}, {"issuer", Issuer},
            {"clientId", ClientId}, {"subject", c.subject}, {"credentialsSha256", binding},
            {"token", access.token}, {"savedAt", access.savedAt}, {"expiresAt", access.expiresAt}});
    } catch (...) { /* Optional cache failures must never turn a successful login into a logout. */ }
}
std::string DpapiCredentials::ReadDisplayName(const Credentials& c) {
    try {
        const auto data = Read(root_ / L"account.display");
        if (!data) return {};
        const auto j = Decode(*data);
        if (!j.is_object() || j.size() != 5 || !j.at("version").is_number_integer() || j.at("version") != 1 ||
            j.at("issuer") != Issuer || j.at("clientId") != ClientId || j.at("subject") != c.subject) return {};
        const auto name = j.at("displayName").get<std::string>();
        return ValidDisplayName(c, name) ? name : std::string{};
    } catch (...) { return {}; }
}
std::string DpapiCredentials::LoadDisplayName(const Credentials& c) {
    try {
        std::lock_guard lock(mutex_);
        auto name = ReadDisplayName(c);
        if (name.empty() || !MatchingEnvelope(c)) return {};
        return name;
    } catch (...) { return {}; }
}
void DpapiCredentials::SaveDisplayName(const Credentials& c, std::string_view name) {
    try {
        if (!ValidDisplayName(c, name)) return;
        std::lock_guard lock(mutex_);
        if (ReadDisplayName(c) == name || !MatchingEnvelope(c)) return;
        WriteProtected(root_ / L"account.display", Json{{"version", 1}, {"issuer", Issuer}, {"clientId", ClientId},
            {"subject", c.subject}, {"displayName", std::string(name)}});
    } catch (...) { /* A missing display hint never prevents login. */ }
}
std::optional<CachedAvatar> DpapiCredentials::LoadDisplayAvatar(const Credentials& c) {
    try {
        std::lock_guard lock(mutex_);
        const auto data = Read(root_ / L"account.avatar", AvatarEnvelopeLimit);
        if (!data || !MatchingEnvelope(c)) return {};
        auto plain = Protect(*data, true, AvatarEnvelopeLimit);
        WipeBuffer wipe{plain.data(), plain.size()};
        const std::string_view payload(reinterpret_cast<const char*>(plain.data()), plain.size());
        const auto split = payload.find('\n');
        if (split > AvatarHeaderLimit) return {};
        const auto j = StrictJson(payload.substr(0, split), AvatarHeaderLimit);
        if (!j.is_object() || j.size() != 6 || !j.at("version").is_number_integer() || j.at("version") != 1 ||
            j.at("issuer") != Issuer || j.at("clientId") != ClientId || j.at("subject") != c.subject ||
            !j.at("savedAt").is_number_integer()) return {};
        const auto bytes = payload.substr(split + 1);
        auto url = j.at("url").get<std::string>();
        const auto savedAt = j.at("savedAt").get<std::int64_t>();
        if (!ValidDisplayAvatar(url, bytes.size(), savedAt)) return {};
        return CachedAvatar{std::move(url), Bytes(bytes.begin(), bytes.end()), savedAt};
    } catch (...) { return {}; }
}
void DpapiCredentials::SaveDisplayAvatar(const Credentials& c, const CachedAvatar& avatar) {
    try {
        const bool remove = avatar.url.empty() && avatar.bytes.empty();
        if (!remove && !ValidDisplayAvatar(avatar.url, avatar.bytes.size(), avatar.savedAt)) return;
        std::lock_guard lock(mutex_);
        if (!MatchingEnvelope(c)) return;
        const auto path = root_ / L"account.avatar";
        if (remove) { DeleteFileW(path.c_str()); return; }
        // One protected payload, with a single-line JSON header followed by
        // the original bytes. No base64 expansion or sidecar containing the URL.
        auto payload = Json{{"version", 1}, {"issuer", Issuer}, {"clientId", ClientId},
            {"subject", c.subject}, {"url", avatar.url}, {"savedAt", avatar.savedAt}}.dump();
        if (payload.size() > AvatarHeaderLimit) return;
        payload.push_back('\n');
        payload.append(reinterpret_cast<const char*>(avatar.bytes.data()), avatar.bytes.size());
        WipeBuffer wipe{payload.data(), payload.size()};
        const auto encrypted = Protect(payload, false, AvatarEnvelopeLimit);
        if (encrypted.size() > AvatarEnvelopeLimit) return;
        AtomicWrite(path, std::string_view(reinterpret_cast<const char*>(encrypted.data()), encrypted.size()));
    } catch (...) { /* Optional image storage cannot affect the authenticated session. */ }
}
void DpapiCredentials::Clear() {
    std::lock_guard lock(mutex_);
    const auto error = DeleteFileW((root_ / L"account.credentials").c_str()) ? ERROR_SUCCESS : GetLastError();
    DeleteFileW((root_ / L"account.session").c_str());
    DeleteFileW((root_ / L"account.display").c_str());
    DeleteFileW((root_ / L"account.avatar").c_str());
    if (error != ERROR_SUCCESS && error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) throw Failure(Error::Storage);
}
void DpapiCredentials::ReserveWallpaperDownload(std::int64_t day, std::string_view subject, unsigned limit) {
    ChangeWallpaperQuota(day, subject, limit, false);
}
void DpapiCredentials::ReleaseWallpaperDownload(std::int64_t day, std::string_view subject) {
    ChangeWallpaperQuota(day, subject, subject.empty() ? GuestWallpaperTotalLimit : SignedInWallpaperReservationLimit, true);
}
void DpapiCredentials::ChangeWallpaperQuota(std::int64_t day, std::string_view subject, unsigned limit, bool release) {
    std::lock_guard lock(mutex_);
    // Accept both current account ceilings and the legacy bounded argument.
    const bool validLimit = subject.empty() ? limit == GuestWallpaperTotalLimit :
        (limit == SignedInWallpaperReservationLimit || limit == PaidWallpaperDailyLimit ||
            limit == MemberWallpaperDailyLimit);
    if (day < 0 || subject.size() > 512 || !validLimit) throw Failure(Error::InvalidCommand);
    // Serialize independent processes using this same per-user storage root.
    const auto name = std::wstring(L"Local") + wchar_t(92) + L"Lume.WallpaperQuota." + Wide(Base64(entropy_));
    Handle owner{CreateMutexW(nullptr, FALSE, name.c_str())};
    if (!owner.value || owner.value == INVALID_HANDLE_VALUE) throw Failure(Error::Storage);
    const auto wait = WaitForSingleObject(owner.value, 5000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) throw Failure(Error::Storage);
    struct Unlock { HANDLE handle; ~Unlock() { ReleaseMutex(handle); } } unlock{owner.value};
    const auto path = root_ / L"wallpaper-quota.dat";
    WallpaperQuota quota{day, 0, {}};
    if (const auto stored = Read(path)) {
        const auto plain = Protect(*stored, true);
        const auto json = StrictJson(std::string_view(reinterpret_cast<const char*>(plain.data()), plain.size()), 32768);
        // Version 2 adds the lifetime guest count; a version 1 ledger had none.
        const int version = json.is_object() ? json.value("version", 0) : 0;
        if (!json.is_object() || (version != 1 && version != 2) || json.size() != (version == 2 ? 5u : 4u) ||
            (version == 2 && (!json.contains("guest") || !json.at("guest").is_number_unsigned() ||
                json.at("guest") > GuestWallpaperTotalLimit)) ||
            !json.at("day").is_number_integer() || json.at("day") < 0 ||
            !json.at("total").is_number_unsigned() || json.at("total") > SignedInWallpaperReservationLimit ||
            !json.at("accounts").is_object())
            throw Failure(Error::Storage);
        quota.day = json.at("day").get<std::int64_t>(); quota.total = json.at("total").get<unsigned>();
        if (version == 2) quota.guest = json.at("guest").get<unsigned>();
        for (const auto& item : json.at("accounts").items()) {
            if (item.key().empty() || item.key().size() > 512 || !item.value().is_number_unsigned() ||
                item.value() > quota.total) throw Failure(Error::Storage);
            quota.accounts[item.key()] = item.value().get<unsigned>();
        }
        if (day > quota.day && !release) quota = WallpaperQuota{day, 0, {}, quota.guest};
    }
    if (release) {
        // A guest refund returns its lifetime slot even across midnight.
        if (subject.empty() && quota.guest) --quota.guest;
        if (day == quota.day && quota.total) {
            if (!subject.empty()) {
                const auto account=quota.accounts.find(std::string(subject));
                if (account==quota.accounts.end() || !account->second) return;
                if (!--account->second) quota.accounts.erase(account);
            }
            --quota.total;
        }
    } else {
        if (subject.empty() ? quota.guest >= limit : quota.accounts[std::string(subject)] >= limit)
            throw Failure(Error::WallpaperQuota);
        ++quota.total;
        if (subject.empty()) ++quota.guest; else ++quota.accounts[std::string(subject)];
    }
    const auto text = Json{{"version", 2}, {"day", quota.day}, {"total", quota.total}, {"accounts", quota.accounts},
        {"guest", quota.guest}}.dump();
    // Never persist a ledger that the bounded JSON reader cannot reopen.
    if (text.size() > 32768) throw Failure(Error::Storage);
    const auto encoded = Protect(text, false);
    AtomicWrite(path, std::string_view(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
}
std::string DpapiCredentials::DeviceId() {
    std::lock_guard lock(mutex_);
    if (auto saved = Read(root_ / L"account.device")) {
        if (saved->size() < 32 || saved->size() > 80 || saved->find_first_not_of("0123456789abcdefABCDEF-") != saved->npos)
            throw Failure(Error::CredentialCorrupt);
        return *saved;
    }
    auto bytes = RandomBytes(16);
    bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3f) | 0x80);
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id += '-';
        id += hex[bytes[i] >> 4]; id += hex[bytes[i] & 15];
    }
    AtomicWrite(root_ / L"account.device", id); return id;
}
}
