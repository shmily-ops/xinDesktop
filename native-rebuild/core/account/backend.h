#pragma once
#include "core/account/jwt.h"
#include "core/account/ports.h"
namespace lume::account {
struct Profile {
    std::string id, displayName, avatarUrl;
    bool vip = false;
    std::string vipExpiresAt;
};
struct WallpaperEngagement {
    std::uint64_t likes = 0, downloads = 0;
    bool liked = false;
};
struct MembershipOrder {
    std::string orderId, paymentId, planId, codeUrl, state;
};
std::int64_t UnixNow();
std::optional<std::int64_t> ParseIsoTime(std::string_view);
std::string IsoTime(std::int64_t milliseconds);

// Owned exclusively by the session worker; no HWND or page/DOM dependency.
class Backend final {
public:
    Backend(std::shared_ptr<ITransport>, std::shared_ptr<ICredentials>, Clock);
    Profile Login(const Grant&, const Cancellation&);
    std::optional<Profile> Restore(const Cancellation&,
        const std::function<void(std::string, std::string)>& displayHint = {});
    Profile Refresh(const Cancellation&);
    Profile UpdateName(std::string_view, const Cancellation&);
    Profile UploadAvatar(Avatar, const Cancellation&);
    bool HasPendingAvatar() const { return !pendingAvatar_.empty(); }
    // The read captures only an unauthenticated image request and its transport.
    // Only the account worker can commit the result to a verified profile.
    using AvatarRead = std::function<Avatar(const Cancellation&)>;
    AvatarRead PendingAvatarRead() const;
    void ApplyPendingAvatar(Avatar, const Cancellation&);
    void LoadPendingAvatar(const Cancellation&);
    void CheckDevice(const Cancellation&);
    MembershipOrder CreateMembershipCheckout(std::string_view planId, const Cancellation&,
        const MembershipOrder* previous = nullptr);
    std::string MembershipCheckoutStatus(const MembershipOrder&, const Cancellation&);
    void RefreshMembershipProfile(const Cancellation&);
    WallpaperEngagement WallpaperStats(std::string_view id, const Cancellation&,
        const Cancellation* accountCancellation = nullptr);
    WallpaperEngagement SetWallpaperLike(std::string_view id, bool liked, const Cancellation&,
        const Cancellation* accountCancellation = nullptr);
    void RecordWallpaperDownload(std::string_view id, std::string_view sourceUrl, const Cancellation&);
    void AuthorizeWallpaperDownload(std::string_view id, std::string_view sourceUrl, const Cancellation&);
    // Successful admission may return an empty URL: use the original catalog route.
    std::string AuthorizeWallpaperDelivery(std::string_view id, std::string_view sourceUrl, const Cancellation&,
        bool requestDelivery = true);
    void Logout();
    bool SignedIn() const { return !access_.empty() && credentials_.has_value() && profile_.has_value(); }
    const std::optional<Profile>& Current() const { return profile_; }
private:
    struct Record { Profile profile; std::string owner, name, avatar; };
    std::string ClaimWallpaperDownload(std::string_view id, std::string_view sourceUrl, const Cancellation&,
        bool requestDelivery);
    HttpResponse Send(HttpRequest, const Cancellation&, const Cancellation* accountCancellation = nullptr);
    HttpResponse Receive(HttpRequest&, HttpResponse, const Cancellation&, const Cancellation* accountCancellation);
    Json SendJson(HttpRequest, const Cancellation&, const Cancellation* accountCancellation = nullptr);
    void Discover(const Cancellation&);
    Json VerificationKeys(const Cancellation&);
    Profile Exchange(std::string body, const Grant*, const Credentials*, const Cancellation&);
    Record VerifyAccount(std::string_view access, const Credentials&, bool registration, const Cancellation&);
    std::optional<Profile> TryCachedAccess(const Credentials&, const Cancellation&);
    void CacheAccess() const noexcept;
    void RememberDisplayName() const noexcept;
    void RememberAvatar(const std::string& url, const Bytes& bytes) const noexcept;
    // True when refresh already revalidated the device for this operation.
    bool EnsureAccess(const Cancellation&);
    Record GetAccount(std::string_view access, std::string subject, const Cancellation&);
    Record ParseAccount(const Json&, const std::string& subject);
    void Device(std::string_view access, bool registration, const Cancellation&);
    std::string LoadAvatar(const std::string& url, const Cancellation&);
    void UpdateColumn(const Record&, const char* column, const std::string& value, const Cancellation&);
    void Save(const Credentials&, const Cancellation&);
    void FailureCleanup(Error, bool refreshGrant = false);
    void Reset();
    std::shared_ptr<ITransport> http_;
    std::shared_ptr<ICredentials> store_;
    Clock clock_;
    // Server time minus this PC's clock, learned from response Date headers.
    // Token times are the server's; a PC clock that is off by more than the
    // validation leeway would otherwise reject every sign-in.
    std::int64_t skew_ = 0;
    std::int64_t Now() const { return clock_() + skew_; }
    bool discovered_ = false;
    bool exchanging_ = false;
    bool checkingCache_ = false;
    bool revalidateAccess_ = false;
    std::string access_;
    std::int64_t expires_ = 0;
    std::optional<Credentials> credentials_;
    std::optional<Profile> profile_;
    std::string pendingAvatar_;
};
}
