#pragma once
#include "core/account/security.h"
#include <atomic>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
namespace lume::account {
class Cancellation final {
public:
    Cancellation() = default;
    // Scoped child for a joined read only. It may stop independently but
    // must never outlive the parent account operation.
    explicit Cancellation(const Cancellation* parent) : parent_(parent) {}
    void Cancel(bool forgetCredentials = true) noexcept {
        if (forgetCredentials) forgetCredentials_.store(true);
        cancelled_.store(true);
    }
    bool Cancelled() const noexcept { return cancelled_.load() || (parent_ && parent_->Cancelled()); }
    bool ForgetCredentials() const noexcept { return forgetCredentials_.load(); }
    void Check() const { if (Cancelled()) throw Failure(Error::Cancelled); }
private:
    const Cancellation* parent_ = nullptr;
    std::atomic<bool> cancelled_{false};
    std::atomic<bool> forgetCredentials_{false};
};
struct HttpRequest {
    Target target = Target::Discovery;
    std::string method = "GET", url, bearer, body;
    std::map<std::string, std::string> headers;
    std::size_t maxResponse = 256 * 1024;
};
struct HttpResponse {
    unsigned status = 0;
    std::string body, contentType;
    std::int64_t date = 0; // The server's Date header in Unix seconds, 0 when absent.
    std::string location{}; // Only the unfollowed wallpaper ticket redirect.
};
class ITransport {
public:
    virtual ~ITransport() = default;
    // Opt in only if separate requests can safely share this transport.
    virtual bool SupportsConcurrentGet() const noexcept { return false; }
    virtual HttpResponse Send(const HttpRequest&, const Cancellation&) = 0;
};
struct Credentials { std::string refreshToken, subject, nonce; };
struct CachedAccess {
    std::string token;
    std::int64_t savedAt = 0, expiresAt = 0;
};
struct CachedAvatar {
    std::string url;
    Bytes bytes;
    std::int64_t savedAt = 0;
};
// Local lifetime ceiling, also used to validate existing v2 guest ledgers.
// Keep it stable when the server changes the free download allowance.
inline constexpr unsigned GuestWallpaperTotalLimit = 10;
// Preserve the old bounded reservation argument for existing callers.
inline constexpr unsigned MemberWallpaperDailyLimit = 10;
inline constexpr unsigned PaidWallpaperDailyLimit = 35;
// Free and allowlisted accounts share the server's identity check. Their
// local daily reservations track usage without guessing the server's tier.
inline constexpr unsigned SignedInWallpaperReservationLimit =
    std::numeric_limits<unsigned>::max();
struct WallpaperQuota {
    std::int64_t day = 0;
    unsigned total = 0;
    std::map<std::string, unsigned> accounts;
    // Guest downloads ever made on this device; never reset by a new day.
    unsigned guest = 0;
};
class ICredentials {
public:
    virtual ~ICredentials() = default;
    virtual std::optional<Credentials> Load() = 0;
    virtual void Save(const Credentials&) = 0;
    virtual void Clear() = 0;
    virtual std::optional<CachedAccess> LoadAccess(const Credentials&) { return {}; }
    virtual void SaveAccess(const Credentials&, const CachedAccess&) {}
    // A display hint is never an authenticated profile or an entitlement.
    virtual std::string LoadDisplayName(const Credentials&) { return {}; }
    virtual void SaveDisplayName(const Credentials&, std::string_view) {}
    virtual std::optional<CachedAvatar> LoadDisplayAvatar(const Credentials&) { return {}; }
    // An empty URL and image remove the current account's display hint.
    virtual void SaveDisplayAvatar(const Credentials&, const CachedAvatar&) {}
    virtual std::string DeviceId() = 0;
    // Atomic daily reservation. Logout never clears this device ledger.
    // Implementations must fail closed when storage cannot be committed.
    virtual void ReserveWallpaperDownload(std::int64_t day, std::string_view subject, unsigned limit) = 0;
    virtual void ReleaseWallpaperDownload(std::int64_t day, std::string_view subject) = 0;
};
struct Avatar { Bytes bytes; std::string mime; };
// Windows implements byte validation/decoding; the core never trusts a filename.
Avatar ValidateAvatar(Bytes);
std::string AvatarDataUrl(const Avatar&);
using Clock = std::function<std::int64_t()>;
}
