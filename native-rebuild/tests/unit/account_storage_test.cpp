#include <iostream>
#include "platform/windows/account/credentials.h"
#include "unique_test_directory.h"
#include <fstream>
#include <cstdlib>
using namespace lume::account;
using namespace lume::platform::windows::account;
namespace {
void Expect(bool ok, const char* why) { if (!ok) { std::cerr << why << '\n'; std::exit(1); } }
std::string ReadFixture(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Expect(file.good(), "open isolated DPAPI fixture");
    return std::string((std::istreambuf_iterator<char>(file)), {});
}
void CorruptFixture(const std::filesystem::path& path) {
    auto corrupt = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Expect(corrupt != INVALID_HANDLE_VALUE, "open encrypted fixture for corruption");
    const char text[] = "corrupt fixture"; DWORD written = 0;
    Expect(WriteFile(corrupt, text, sizeof(text), &written, nullptr) && SetEndOfFile(corrupt),
        "corrupt fixture bytes actually written");
    CloseHandle(corrupt);
}
void TestDisplayName(const std::filesystem::path& root) {
    const auto path = root / "account.display";
    const auto primary = root / "account.credentials";
    DpapiCredentials store(root.u8string()), restarted(root.u8string());
    const Credentials first{"fixture-first", "fixture-subject", "fixture-nonce"};
    const Credentials rotated{"fixture-next", first.subject, first.nonce};
    const Credentials other{"fixture-other", "other-subject", "other-nonce"};
    const auto name = std::string(254, 'x') + "\xf0\x9f\x8c\x99"; // Exactly 256 UTF-16 units.
    store.SaveDisplayName(first, name);
    Expect(!std::filesystem::exists(path), "display hint requires persisted credentials");
    store.Save(first);
    Expect(restarted.LoadDisplayName(first).empty(), "legacy store has no display hint");
    const auto original = ReadFixture(primary);
    for (const auto& invalid : {std::string{}, name + "x", std::string("a\0b", 3), std::string("a\nb"),
        std::string("a\xc2\x85"), std::string("a\xff"), first.refreshToken, first.nonce}) {
        store.SaveDisplayName(first, invalid);
        Expect(!std::filesystem::exists(path), "reject unsafe display hint");
    }
    store.SaveDisplayName(first, name);
    const auto cipher = ReadFixture(path);
    Expect(cipher.find(name) == std::string::npos && cipher.find(first.subject) == std::string::npos &&
        ReadFixture(primary) == original && restarted.LoadDisplayName(first) == name, "encrypted isolated display hint");
    store.Save(rotated);
    Expect(restarted.LoadDisplayName(rotated) == name && restarted.LoadDisplayName(first).empty() &&
        restarted.LoadDisplayName({rotated.refreshToken, rotated.subject, "stale-nonce"}).empty(),
        "only the newest credentials can use a hint after renewal");
    restarted.SaveDisplayName(first, "stale rename");
    Expect(ReadFixture(path) == cipher, "stale callers cannot change the hint");
    restarted.SaveDisplayName(rotated, name);
    Expect(ReadFixture(path) == cipher, "unchanged names do not rewrite the hint");
    restarted.SaveDisplayName(rotated, "Renamed");
    Expect(store.LoadDisplayName(rotated) == "Renamed", "updated name replaces the old hint");
    store.Save(other);
    Expect(restarted.LoadDisplayName(rotated).empty() && restarted.LoadDisplayName(other).empty(),
        "neither an old caller nor a new account can retrieve another subject's name");
    store.SaveDisplayName(other, "Another user");
    CorruptFixture(path);
    const auto current = restarted.Load();
    Expect(restarted.LoadDisplayName(other).empty() && current && current->subject == other.subject,
        "a corrupt hint has no effect on the primary");
    store.SaveDisplayName(other, "Recovered");
    Expect(restarted.LoadDisplayName(other) == "Recovered", "the next verified name repairs the cache");
    const auto held = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Expect(held != INVALID_HANDLE_VALUE, "hold isolated hint against reads and removal");
    Expect(restarted.LoadDisplayName(other).empty(), "a locked hint does not block restore");
    store.SaveDisplayName(other, "Blocked");
    store.Clear();
    CloseHandle(held);
    Expect(!store.Load() && std::filesystem::exists(path) && restarted.LoadDisplayName(other).empty(),
        "logout prevents the use of an orphaned display hint");
    store.Save(other);
    CorruptFixture(primary);
    Expect(restarted.LoadDisplayName(other).empty(), "a corrupt primary cannot authorize the hint");
    store.Clear();
    Expect(!std::filesystem::exists(path), "logout removes the display hint");
}
void TestDisplayAvatar(const std::filesystem::path& root) {
    const auto path = root / "account.avatar";
    const auto primary = root / "account.credentials";
    DpapiCredentials store(root.u8string()), restarted(root.u8string());
    const Credentials first{"fixture-first", "fixture-subject", "fixture-nonce"};
    const Credentials rotated{"fixture-next", first.subject, first.nonce};
    const Credentials other{"fixture-other", "other-subject", "other-nonce"};
    const std::string url = "https://static.lumedesktop.com/lume-avatars/fixture.png";
    // The storage layer round-trips opaque binary data. Decoding and freshness
    // checks belong to the account backend, not the protected file reader.
    const CachedAvatar image{url, {0, 10, 13, 0x80, 0xff, 0, 7}, 123456};
    store.SaveDisplayAvatar(first, image);
    Expect(!std::filesystem::exists(path), "avatar requires a persisted primary");
    store.Save(first);
    store.SaveDisplayName(first, "Fixture");
    const auto original = ReadFixture(primary);
    Expect(!restarted.LoadDisplayAvatar(first), "older credentials without an avatar remain usable");
    store.SaveDisplayAvatar(first, {"https://untrusted.example/fixture.png", image.bytes, image.savedAt});
    store.SaveDisplayAvatar(first, {"http://static.lumedesktop.com/fixture.png", image.bytes, image.savedAt});
    store.SaveDisplayAvatar(first, {url, Bytes(MaxAvatarBytes + 1, 0x5a), image.savedAt});
    store.SaveDisplayAvatar(first, {url, image.bytes, 0});
    Expect(!std::filesystem::exists(path), "invalid URLs, oversized images and invalid timestamps are rejected");

    store.SaveDisplayAvatar(first, {url, Bytes(MaxAvatarBytes, 0x5a), image.savedAt});
    {
        const auto maximum = restarted.LoadDisplayAvatar(first);
        Expect(maximum && maximum->bytes == Bytes(MaxAvatarBytes, 0x5a) &&
            ReadFixture(path).find(std::string(64, 'Z')) == std::string::npos,
            "the full avatar size limit works without storing raw image bytes in plaintext");
    }
    store.SaveDisplayAvatar(first, image);
    const auto cipher = ReadFixture(path);
    const auto saved = restarted.LoadDisplayAvatar(first);
    Expect(saved && saved->url == url && saved->bytes == image.bytes && saved->savedAt == image.savedAt &&
        cipher.find(url) == std::string::npos && cipher.find(first.subject) == std::string::npos &&
        ReadFixture(primary) == original, "one encrypted avatar replaces the previous image without changing the primary");
    store.SaveDisplayAvatar(first, {url, {}, image.savedAt});
    store.SaveDisplayAvatar(first, {{}, image.bytes, image.savedAt});
    Expect(ReadFixture(path) == cipher, "partial image records cannot erase a usable avatar");
    const auto copy = root / "copy";
    DpapiCredentials separate(copy.u8string());
    separate.Save(first);
    std::filesystem::copy_file(path, copy / "account.avatar");
    Expect(!separate.LoadDisplayAvatar(first), "avatar ciphertext is bound to its original store");

    store.Save(rotated);
    const auto renewed = restarted.LoadDisplayAvatar(rotated);
    Expect(renewed && renewed->bytes == image.bytes && !restarted.LoadDisplayAvatar(first) &&
        !restarted.LoadDisplayAvatar({rotated.refreshToken, rotated.subject, "wrong-nonce"}),
        "same subject retains the display image only with current credentials");
    restarted.SaveDisplayAvatar(first, {url, {1, 2, 3}, image.savedAt + 1});
    restarted.SaveDisplayAvatar(first, {});
    Expect(ReadFixture(path) == cipher, "stale callers cannot replace or clear the current avatar");
    store.Save(other);
    Expect(!restarted.LoadDisplayAvatar(rotated) && !restarted.LoadDisplayAvatar(other),
        "a new account cannot inherit a previous subject's image");
    store.SaveDisplayAvatar(other, image);
    store.SaveDisplayAvatar(other, {});
    Expect(!std::filesystem::exists(path) && store.Load().has_value(), "an absent profile image clears only the avatar");
    store.SaveDisplayName(other, "Other");
    store.SaveDisplayAvatar(other, image);
    CorruptFixture(path);
    Expect(!restarted.LoadDisplayAvatar(other) && restarted.LoadDisplayName(other) == "Other",
        "a corrupt avatar cannot invalidate the name or sign-in");
    store.SaveDisplayAvatar(other, image);
    Expect(restarted.LoadDisplayAvatar(other).has_value(), "a verified avatar repairs the optional cache");
    const auto held = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Expect(held != INVALID_HANDLE_VALUE, "lock the isolated display image");
    Expect(!restarted.LoadDisplayAvatar(other), "a locked avatar is a cache miss");
    store.SaveDisplayAvatar(other, image);
    store.Clear();
    CloseHandle(held);
    Expect(std::filesystem::exists(path) && !restarted.LoadDisplayAvatar(other) && !restarted.Load(),
        "orphaned avatar cannot restore a signed-out identity");
    store.Save(other);
    CorruptFixture(primary);
    Expect(!restarted.LoadDisplayAvatar(other), "a damaged primary cannot authorize an avatar");
    store.Clear();
    Expect(!std::filesystem::exists(path), "logout removes the persisted display image");
}
}
int main() {
    const auto root = UniqueTestDirectory(std::filesystem::path(LUME_ACCOUNT_TEST_ARTIFACTS), "lume-account-test-");
    TestDisplayName(root / "display");
    TestDisplayAvatar(root / "avatar");
    DpapiCredentials first((root / "one").u8string()), second((root / "two").u8string());
    Expect(!first.Load() && !second.Load(), "empty isolated stores");
    Credentials saved{"fixture-refresh-secret", "fixture-subject", "fixture-nonce"};
    const CachedAccess access{"fixture-access-only", 1000, 4600};
    const auto sessionPath = root / "one" / "account.session";
    first.SaveAccess(saved, access);
    Expect(!std::filesystem::exists(sessionPath), "access cache needs a matching persisted credential");
    auto device = first.DeviceId();
    Expect(device.size() == 36 && device[14] == '4' && std::string("89ab").find(device[19]) != std::string::npos &&
        device.find_first_not_of("0123456789abcdef-") == std::string::npos, "legacy-compatible CNG UUID-v4 device id");
    Expect(!device.empty() && first.DeviceId() == device && second.DeviceId() != device, "stable isolated device id");
    first.Save(saved);
    auto loaded = first.Load();
    Expect(loaded && loaded->refreshToken == saved.refreshToken && loaded->subject == saved.subject &&
        loaded->nonce == saved.nonce && !second.Load(), "DPAPI roundtrip isolation");
    auto path = root / "one" / "account.credentials";
    const auto cipher = ReadFixture(path);
    Expect(cipher.find(saved.refreshToken) == std::string::npos, "no plaintext refresh token on disk");
    Expect(!first.LoadAccess(saved), "legacy credentials do not require a cache");
    first.SaveAccess(saved, {saved.refreshToken, 1000, 4600});
    first.SaveAccess(saved, {"invalid\r\naccess", 1000, 4600});
    first.SaveAccess(saved, {access.token, 4600, 1000});
    Expect(!std::filesystem::exists(sessionPath), "never duplicate a refresh token or cache malformed access");
    first.SaveAccess(saved, access);
    DpapiCredentials restarted((root / "one").u8string());
    auto cached = restarted.LoadAccess(saved);
    Expect(cached && cached->token == access.token && cached->savedAt == access.savedAt &&
        cached->expiresAt == access.expiresAt, "DPAPI access roundtrip after restart");
    const auto sessionCipher = ReadFixture(sessionPath);
    Expect(sessionCipher.find(access.token) == std::string::npos && sessionCipher.find(saved.subject) == std::string::npos &&
        ReadFixture(path) == cipher, "access cache is encrypted and does not rewrite refresh credentials");
    for (const auto& mismatch : {Credentials{"another-refresh", saved.subject, saved.nonce},
        Credentials{saved.refreshToken, "another-subject", saved.nonce},
        Credentials{saved.refreshToken, saved.subject, "another-nonce"}}) {
        Expect(!first.LoadAccess(mismatch), "caller cannot read with mismatched credentials");
        first.SaveAccess(mismatch, {"wrong-access", 1000, 4600});
        Expect(ReadFixture(sessionPath) == sessionCipher, "stale caller cannot displace a current cache");
    }
    first.Save(saved);
    Expect(ReadFixture(path) != cipher && !restarted.LoadAccess(saved),
        "fresh DPAPI envelope invalidates stale access even when refresh text is unchanged");
    first.SaveAccess(saved, access);
    CorruptFixture(sessionPath);
    Expect(!restarted.LoadAccess(saved) && restarted.Load().has_value(),
        "corrupt access cache falls back to intact credentials");
    first.SaveAccess(saved, access);
    const auto hold = CreateFileW(sessionPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Expect(hold != INVALID_HANDLE_VALUE, "hold the isolated cache against deletion");
    first.Clear();
    CloseHandle(hold);
    Expect(!first.Load() && !restarted.LoadAccess(saved) && std::filesystem::exists(sessionPath),
        "a locked cache cannot block logout or authorize a user after logout");
    first.Clear();
    Expect(!std::filesystem::exists(sessionPath), "clear removes an orphaned cache when the file is available");
    first.Save(saved);
    first.SaveAccess(saved, access);
    std::filesystem::copy_file(path, root / "two" / "account.credentials");
    std::filesystem::copy_file(sessionPath, root / "two" / "account.session");
    Expect(!second.LoadAccess(saved), "copied credentials and cache are bound to the original directory");
    bool rejected = false;
    try { second.Load(); } catch (const Failure& e) { rejected = e.code == Error::CredentialCorrupt; }
    Expect(rejected, "cipher bound to storage location");
    CorruptFixture(path);
    Expect(!first.LoadAccess(saved), "access alone cannot restore a corrupt refresh credential");
    rejected = false;
    try { first.Load(); } catch (const Failure& e) { rejected = e.code == Error::CredentialCorrupt; }
    Expect(rejected, "corruption rejected, no silent successful restore");
    first.Clear(); Expect(!first.Load() && first.DeviceId() == device, "clear credentials keeps device identity");
    const auto exhausted = [&](DpapiCredentials& target, std::int64_t day, std::string_view subject, unsigned limit) {
        try { target.ReserveWallpaperDownload(day, subject, limit); }
        catch (const Failure& e) { return e.code == Error::WallpaperQuota; }
        return false;
    };
    // A guest has ten downloads in total on this device, kept across restarts
    // and days; signed-in use does not spend them.
    for (unsigned i = 0; i < GuestWallpaperTotalLimit - 1; ++i)
        (i % 2 ? first : restarted).ReserveWallpaperDownload(20000 + i / 3, {}, GuestWallpaperTotalLimit);
    for (unsigned i = 0; i < 12; ++i)
        first.ReserveWallpaperDownload(20004, "member", SignedInWallpaperReservationLimit);
    restarted.ReserveWallpaperDownload(20004, {}, GuestWallpaperTotalLimit);
    Expect(exhausted(first, 20004, {}, GuestWallpaperTotalLimit), "eleventh guest download blocked across restart and days");
    Expect(exhausted(restarted, 20100, {}, GuestWallpaperTotalLimit), "a later day does not restore the guest total");
    Expect(exhausted(first, 19000, {}, GuestWallpaperTotalLimit), "rolling the clock back does not restore it either");
    first.ReleaseWallpaperDownload(20200, {});
    restarted.ReserveWallpaperDownload(20200, {}, GuestWallpaperTotalLimit);
    Expect(exhausted(first, 20200, {}, GuestWallpaperTotalLimit), "a failed admission refunds exactly one guest download");
    first.Clear();
    Expect(exhausted(restarted, 20200, {}, GuestWallpaperTotalLimit), "clearing credentials keeps the guest total");
    first.ReserveWallpaperDownload(20200, "member", SignedInWallpaperReservationLimit);
    // Signed-in reservations defer the final tier limit to the server.
    for (unsigned i = 0; i < 12; ++i)
        first.ReserveWallpaperDownload(20002, "member-" + std::to_string(i), SignedInWallpaperReservationLimit);
    for (unsigned i = 0; i < 12; ++i)
        restarted.ReleaseWallpaperDownload(20002, "member-" + std::to_string(i));
    bool invalidLimit = false;
    try { first.ReserveWallpaperDownload(20203, {}, SignedInWallpaperReservationLimit); }
    catch (const Failure& e) { invalidLimit = e.code == Error::InvalidCommand; }
    Expect(invalidLimit, "signed-in reservation limit cannot enlarge guest allowance");
    std::filesystem::create_directory(path);
    bool saveFailed = false;
    try { first.Save(saved); } catch (const Failure& e) { saveFailed = e.code == Error::Storage; }
    Expect(saveFailed, "atomic replace failure reported");
    // Exact directory was uniquely allocated above; no user data enters this test.
    std::filesystem::remove_all(root);
    std::cout << "account DPAPI roundtrip, corruption, isolation and save failure passed\n";
}
