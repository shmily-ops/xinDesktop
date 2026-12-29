#include "core/account/backend.h"
#include "core/application_settings/application_settings.h"
#include "core/wallpaper/member_delivery.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include <algorithm>
#include <cctype>
#include <future>
#include <limits>
namespace lume::account {
namespace {
constexpr char AccountOrigin[] = "https://account.lumedesktop.com";
std::string Text(const Json& j, const char* name, std::size_t cap, bool required = true) {
    if (!j.contains(name)) { if (!required) return {}; throw Failure(Error::InvalidResponse); }
    if (!j[name].is_string()) throw Failure(Error::InvalidResponse);
    auto text = j[name].get<std::string>();
    if ((required && text.empty()) || text.size() > cap || text.find('\0') != text.npos ||
        text.find_first_of("\r\n") != text.npos) throw Failure(Error::InvalidResponse);
    for (auto c : Wide(text)) if (c < 32 || (c >= 127 && c <= 159)) throw Failure(Error::InvalidResponse);
    return text;
}
// Display-only profile fields: a value Lume cannot show is treated as absent,
// never as a reason to refuse an otherwise valid sign-in.
std::string ProfileText(const Json& j, const char* name, std::size_t cap) {
    try { return Text(j, name, cap, false); } catch (const Failure&) { return {}; }
}
HttpRequest Request(Target target, const char* method, const std::string& url,
                    std::string_view bearer = {}, std::string body = {}, const char* contentType = nullptr) {
    HttpRequest request;
    request.target = target; request.method = method; request.url = url; request.bearer = bearer; request.body = std::move(body);
    if (contentType) request.headers["content-type"] = contentType;
    return request;
}
HttpResponse Dispatch(ITransport& http, const HttpRequest& request, const Cancellation& cancel) {
    cancel.Check();
    if (!ValidTarget(request.target, request.method, request.url, !request.bearer.empty())) throw Failure(Error::InvalidTarget);
    return http.Send(request, cancel);
}
Avatar FetchAvatar(ITransport& transport, const std::string& url, const Cancellation& cancel) {
    try {
        auto request = Request(Target::AvatarGet, "GET", url);
        request.maxResponse = MaxAvatarBytes;
        auto response = Dispatch(transport, request, cancel);
        cancel.Check();
        if (response.status == 200 && response.body.size() <= MaxAvatarBytes)
            return ValidateAvatar(Bytes(response.body.begin(), response.body.end()));
    } catch (...) { /* An unavailable image must not affect the account. */ }
    cancel.Check();
    return {};
}
// Used only for images already decoded and validated by ValidateAvatar.
std::string DisplayImage(const Avatar& checked) {
    return "data:" + checked.mime + ";base64," + Base64(checked.bytes, false);
}
// Only the transport runs off-worker. Receive(), clock correction, grant
// rotation and all identity checks stay on the account worker.
template<class First>
HttpResponse ReadAlongside(const std::shared_ptr<ITransport>& http, const HttpRequest& read,
                           const Cancellation& cancel, First first) {
    cancel.Check();
    Cancellation child(&cancel);
    std::future<HttpResponse> pending;
    if (http->SupportsConcurrentGet()) {
        try {
            pending = std::async(std::launch::async, [&] { return Dispatch(*http, read, child); });
        } catch (const std::system_error&) { /* No spare worker: run sequentially. */ }
    }
    try { first(); }
    catch (...) {
        child.Cancel(false);
        // Destruction of the async future joins before child goes out of scope.
        throw;
    }
    return pending.valid() ? pending.get() : Dispatch(*http, read, cancel);
}
const Json& MembershipData(const Json& response, std::string_view planId, bool conflict = false) {
    if (!response.is_object() || Text(response, "status", 8) != (conflict ? "error" : "ok") ||
        !response.contains("data") || !response["data"].is_object()) throw Failure(Error::InvalidResponse);
    const auto& data = response["data"];
    const auto fen = MembershipAmountFen(planId);
    if (!fen || Text(data, "planId", 32) != planId || Text(data, "currency", 8) != "CNY" ||
        !data.contains("amount") || !data["amount"].is_number() || data["amount"] != fen / 100 ||
        !data.contains("amountFen") || !data["amountFen"].is_number_integer() || data["amountFen"] != fen ||
        !ValidMembershipPaymentId(Text(data, "paymentId", 100))) throw Failure(Error::InvalidResponse);
    return data;
}
void CheckWallpaperId(std::string_view id) {
    if (!wallpaper::IsSafeWallpaperId(id)) throw Failure(Error::InvalidCommand);
}
WallpaperEngagement ParseEngagement(const Json& value) {
    if (!value.is_object() || !value.contains("ok") || value["ok"] != true ||
        !value.contains("liked") || !value["liked"].is_boolean()) throw Failure(Error::InvalidResponse);
    const auto count = [&](const char* key) {
        if (!value.contains(key) || !value[key].is_number_integer() || value[key] < 0 ||
            value[key] > 9007199254740991ULL) throw Failure(Error::InvalidResponse);
        return value[key].get<std::uint64_t>();
    };
    return {count("likes"), count("downloads"), value["liked"].get<bool>()};
}
bool WallpaperSource(std::string_view source) {
    constexpr std::string_view origin = "https://static.lumedesktop.com";
    if (source.size() > 8192 || source.substr(0, origin.size()) != origin ||
        source.find_first_of("?#\\\r\n") != source.npos || source.find('\0') != source.npos) return false;
    const auto path = source.substr(origin.size());
    for (const auto prefix : {"/lume/wallpapers/official/videos/", "/lume/wallpapers/official/images/",
        "/lume/wallpapers/static/videos/", "/lume/wallpapers/static/images/"}) {
        const std::string_view allowed(prefix);
        if (path.size() > allowed.size() && path.substr(0, allowed.size()) == allowed) {
            // The server also validates decoded path segments before granting a ticket.
            return path.find("/../") == path.npos && path.find("/./") == path.npos;
        }
    }
    return false;
}
}
Backend::Backend(std::shared_ptr<ITransport> http, std::shared_ptr<ICredentials> store, Clock clock)
    : http_(std::move(http)), store_(std::move(store)), clock_(std::move(clock)) {
    if (!http_ || !store_ || !clock_) throw Failure(Error::Service);
}
HttpResponse Backend::Send(HttpRequest request, const Cancellation& cancel, const Cancellation* accountCancellation) {
    return Receive(request, Dispatch(*http_, request, cancel), cancel, accountCancellation);
}
HttpResponse Backend::Receive(HttpRequest& request, HttpResponse response, const Cancellation& cancel,
                              const Cancellation* accountCancellation) {
    cancel.Check();
    if (response.date > 0) {
        // Within half a minute is ordinary drift and Date's one-second steps.
        const auto offset = response.date - clock_();
        skew_ = offset > 30 || offset < -30 ? offset : 0;
    }
    if (checkingCache_ && (response.status == 401 || response.status == 403))
        throw Failure(Error::TokenExpired);
    const auto rejected = [&] {
        return response.status == 401 && !request.bearer.empty() && request.bearer == access_;
    };
    if (rejected()) revalidateAccess_ = true;
    const bool canRefresh = rejected() && !exchanging_ && SignedIn();
    // Device handles this 401 itself: the refresh already includes an online device GET.
    if (canRefresh && request.target == Target::Device && request.method == "GET") return response;
    if (canRefresh && (request.target == Target::ProfileRead ||
         request.target == Target::WallpaperStats || request.target == Target::WallpaperLike ||
         request.target == Target::WallpaperGrant || request.target == Target::MembershipStatus)) {
        // Access tokens can expire earlier than their advertised lifetime. Try
        // one verified refresh. A second 401 fails the operation and requires
        // revalidation before the next protected action, not a credential erase.
        Refresh(accountCancellation ? *accountCancellation : cancel);
        cancel.Check();request.bearer=access_;response=http_->Send(request,cancel);cancel.Check();
        if (rejected()) revalidateAccess_ = true;
    }
    if (response.body.size() > request.maxResponse) throw Failure(Error::InvalidResponse);
    // Only checkout has a structured conflict response. It can identify an
    // existing order for reconciliation, never authorize a QR or entitlement.
    if (request.target == Target::MembershipCheckout && response.status == 409) return response;
    const auto error = MapHttpError(response.status, response.body, request.target);
    if (error != Error::None) throw Failure(error);
    return response;
}
Json Backend::SendJson(HttpRequest request, const Cancellation& cancel, const Cancellation* accountCancellation) {
    return StrictJson(Send(std::move(request), cancel, accountCancellation).body);
}
void Backend::Discover(const Cancellation& cancel) {
    if (discovered_) return;
    const auto j = SendJson(Request(Target::Discovery, "GET", std::string(Issuer) + "/.well-known/openid-configuration"), cancel);
    if (j.value("issuer", "") != Issuer ||
        j.value("authorization_endpoint", "") != std::string(Issuer) + "/login/oauth/authorize" ||
        j.value("token_endpoint", "") != std::string(Issuer) + "/api/login/oauth/access_token" ||
        j.value("jwks_uri", "") != std::string(Issuer) + "/.well-known/jwks" ||
        j.value("userinfo_endpoint", "") != std::string(Issuer) + "/api/userinfo") throw Failure(Error::InvalidResponse);
    discovered_ = true;
}
Json Backend::VerificationKeys(const Cancellation& cancel) {
    auto keys = Request(Target::Jwks, "GET", std::string(Issuer) + "/.well-known/jwks");
    if (discovered_) return SendJson(std::move(keys), cancel);
    // Both URLs are pinned, public and independent.
    auto reply = ReadAlongside(http_, keys, cancel, [&] { Discover(cancel); });
    return StrictJson(Receive(keys, std::move(reply), cancel, nullptr).body);
}
void Backend::Save(const Credentials& value, const Cancellation& cancel) {
    if (cancel.Cancelled() && cancel.ForgetCredentials()) cancel.Check();
    try { store_->Save(value); }
    catch (...) { throw Failure(Error::Storage); }
    if (cancel.Cancelled()) {
        // A cancelled worker must not leave a just-written credential behind.
        if (cancel.ForgetCredentials()) store_->Clear();
        throw Failure(Error::Cancelled);
    }
}
void Backend::Reset() {
    std::fill(access_.begin(), access_.end(), '\0'); access_.clear();
    if (credentials_) {
        std::fill(credentials_->refreshToken.begin(), credentials_->refreshToken.end(), '\0');
        std::fill(credentials_->nonce.begin(), credentials_->nonce.end(), '\0');
    }
    credentials_.reset(); profile_.reset(); pendingAvatar_.clear(); expires_ = 0; revalidateAccess_ = false;
}
void Backend::Logout() { Reset(); store_->Clear(); }
void Backend::FailureCleanup(Error error, bool refreshGrant) {
    if ((refreshGrant && error == Error::AuthRequired) || error == Error::DeviceInactive || error == Error::InvalidToken ||
        error == Error::TokenExpired || error == Error::CredentialCorrupt || error == Error::Storage) {
        Reset();
        try { store_->Clear(); } catch (...) { throw Failure(Error::Storage); }
    }
}
Backend::Record Backend::VerifyAccount(std::string_view access, const Credentials& expected, bool registration,
                                       const Cancellation& cancel) {
    const auto userinfo = SendJson(Request(Target::Userinfo, "GET", std::string(Issuer) + "/api/userinfo", access), cancel);
    if (Text(userinfo, "sub", 512) != expected.subject) throw Failure(Error::InvalidToken);
    if (!registration && !SignedIn() && http_->SupportsConcurrentGet()) {
        // On restore these are two independent reads on different hosts.
        // The profile cannot be consumed until the device is confirmed.
        auto request = Request(Target::ProfileRead, "GET", std::string(Issuer) + "/api/get-account", access);
        auto reply = ReadAlongside(http_, request, cancel, [&] { Device(access, false, cancel); });
        return ParseAccount(StrictJson(Receive(request, std::move(reply), cancel, nullptr).body), expected.subject);
    }
    Device(access, registration, cancel);
    return GetAccount(access, expected.subject, cancel);
}
void Backend::CacheAccess() const noexcept {
    try {
        const auto now = Now();
        if (SignedIn() && !revalidateAccess_ && expires_ > now + 60)
            store_->SaveAccess(*credentials_, {access_, now, expires_});
    } catch (...) { /* Optional cache; the saved refresh grant remains authoritative. */ }
}
void Backend::RememberDisplayName() const noexcept {
    if (!SignedIn() || revalidateAccess_) return;
    try { store_->SaveDisplayName(*credentials_, profile_->displayName); }
    catch (...) { /* An optional label cannot determine sign-in success. */ }
}
void Backend::RememberAvatar(const std::string& url, const Bytes& bytes) const noexcept {
    if (!SignedIn() || revalidateAccess_) return;
    try { store_->SaveDisplayAvatar(*credentials_, {url, bytes, clock_()}); }
    catch (...) { /* Local display cache is optional. */ }
}
std::optional<Profile> Backend::TryCachedAccess(const Credentials& saved, const Cancellation& cancel) {
    std::optional<CachedAccess> cached;
    try { cached = store_->LoadAccess(saved); } catch (...) { return {}; }
    const auto fresh = [&] {
        const auto now = Now();
        return cached && !cached->token.empty() && cached->savedAt > 0 && cached->savedAt <= now &&
            now - cached->savedAt < 3600 && cached->expiresAt > now + 60;
    };
    if (!fresh()) return {};
    // Reuse only an access token obtained from a verified exchange. Always
    // recheck identity, device and current entitlements online. Never extend
    // the cache lifetime by reopening the application.
    struct CacheGuard { bool& active; ~CacheGuard() { active = false; } } guard{checkingCache_};
    checkingCache_ = true;
    try {
        auto record = VerifyAccount(cached->token, saved, false, cancel);
        cancel.Check();
        if (!fresh()) return {}; // Date headers may have corrected the PC clock.
        credentials_ = saved;
        access_ = std::move(cached->token);
        expires_ = cached->expiresAt;
        profile_ = std::move(record.profile);
        pendingAvatar_ = std::move(record.avatar);
        revalidateAccess_ = false;
        RememberDisplayName();
        return profile_;
    } catch (const Failure& error) {
        // A rejected bearer can also be a 200 response with an error
        // envelope. Retry via the original grant once, never on eviction,
        // subject mismatch, network failure or cancellation.
        if (error.code == Error::TokenExpired || error.code == Error::InvalidResponse) return {};
        throw;
    }
}
Profile Backend::Exchange(std::string body, const Grant* grant, const Credentials* retained, const Cancellation& cancel) {
    struct ExchangeGuard { bool& active; ~ExchangeGuard(){active=false;} } guard{exchanging_};
    exchanging_=true;
    // Fetch verification material before the one-shot code/refresh grant is consumed.
    // After a rotation response there must be no network dependency before Save.
    const auto jwks = VerificationKeys(cancel);
    cancel.Check();
    // A refresh can consume R0 even when the app is closing. Finish this bounded
    // request and durably save verified R1 before honouring normal shutdown.
    Cancellation rotation;
    const auto& exchangeCancel = retained ? rotation : cancel;
    const auto tokens = SendJson(Request(Target::Token, "POST", std::string(Issuer) + "/api/login/oauth/access_token", {},
        std::move(body), "application/x-www-form-urlencoded"), exchangeCancel);
    auto access = Text(tokens, "access_token", 16384);
    auto type = Text(tokens, "token_type", 32);
    std::transform(type.begin(), type.end(), type.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (type != "bearer" || !tokens.contains("expires_in") || !tokens["expires_in"].is_number_integer() ||
        tokens["expires_in"] <= 0 || tokens["expires_in"] > 31536000) throw Failure(Error::InvalidResponse);
    Credentials next;
    next.refreshToken = Text(tokens, "refresh_token", 16384, false);
    if (next.refreshToken.empty() && retained) next.refreshToken = retained->refreshToken;
    if (next.refreshToken.empty()) throw Failure(Error::InvalidResponse);
    next.nonce = grant ? grant->nonce : retained->nonce;
    std::int64_t expiry = Now() + tokens["expires_in"].get<std::int64_t>();
    auto id = Text(tokens, "id_token", 32768, false);
    if (id.empty()) {
        if (!retained) throw Failure(Error::InvalidToken);
        next.subject = retained->subject;
    } else {
        auto identity = ValidateIdToken(id, jwks, {Now(), next.nonce, retained ? retained->subject : "",
            retained != nullptr, access, grant ? grant->code : ""});
        next.subject = identity.subject; expiry = std::min(expiry, identity.expires);
    }
    if (retained) {
        // R0 may already be revoked. Commit the validated private rotation before
        // any ancillary request. Do not expose or use its access token until
        // userinfo, device and account identity have all been checked.
        Save(next, cancel);
        credentials_ = next; revalidateAccess_ = true;
    }
    auto record = VerifyAccount(access, next, grant != nullptr, cancel);
    // An initial sign-in can publish the verified account without waiting
    // for the image host. Only the worker keeps the private download URL.
    auto profile = std::move(record.profile);
    const bool initial = !profile_;
    if (!initial) profile.avatarUrl = LoadAvatar(record.avatar, cancel);
    if (!retained) { cancel.Check(); Save(next, cancel); }
    cancel.Check();
    access_ = std::move(access); credentials_ = std::move(next); expires_ = expiry; profile_ = profile;
    pendingAvatar_ = initial ? std::move(record.avatar) : std::string{};
    revalidateAccess_ = false;
    CacheAccess();
    RememberDisplayName();
    return profile;
}
Profile Backend::Login(const Grant& grant, const Cancellation& cancel) {
    try {
        return Exchange("grant_type=authorization_code&client_id=" + std::string(ClientId) +
            "&redirect_uri=" + UrlEncode(LoginRedirectUri(grant.loopbackPort)) + "&code=" + UrlEncode(grant.code) +
            "&code_verifier=" + UrlEncode(grant.verifier), &grant, nullptr, cancel);
    } catch (const Failure& e) { FailureCleanup(e.code); throw; }
}
std::optional<Profile> Backend::Restore(const Cancellation& cancel,
                                       const std::function<void(std::string, std::string)>& displayHint) {
    // A read failure before the exchange cannot have consumed a refresh
    // grant. Preserve the primary so a transient file lock is recoverable.
    bool loaded = false;
    try {
        cancel.Check();
        auto saved = store_->Load();
        loaded = true;
        cancel.Check();
        if (!saved) { Reset(); return {}; }
        const bool initial = !SignedIn();
        std::string image, imageUrl;
        std::int64_t imageTime = 0;
        if (initial && displayHint) {
            std::string label;
            try { label = store_->LoadDisplayName(*saved); } catch (...) {}
            try {
                auto cached = store_->LoadDisplayAvatar(*saved);
                const auto now = clock_();
                if (cached && cached->savedAt > 0 && cached->savedAt <= now &&
                    now - cached->savedAt < 7 * 86400 && ValidTarget(Target::AvatarGet, "GET", cached->url, false)) {
                    image = DisplayImage(ValidateAvatar(std::move(cached->bytes)));
                    imageUrl = std::move(cached->url);
                    imageTime = cached->savedAt;
                }
            } catch (...) { /* Ignore a broken image and continue online verification. */ }
            cancel.Check();
            displayHint(std::move(label), image);
        }
        if (!initial || !TryCachedAccess(*saved, cancel)) {
            Exchange("grant_type=refresh_token&client_id=" + std::string(ClientId) +
                "&refresh_token=" + UrlEncode(saved->refreshToken), nullptr, &*saved, cancel);
        }
        if (!image.empty()) {
            if (pendingAvatar_ == imageUrl) {
                profile_->avatarUrl = std::move(image);
                const auto now = clock_();
                if (now >= imageTime && now - imageTime < 3600) pendingAvatar_.clear();
            } else {
                // A removed or changed avatar must not reappear at the next start.
                RememberAvatar({}, {});
            }
        }
        return profile_;
    } catch (const Failure& e) {
        if (loaded || e.code != Error::Storage) FailureCleanup(e.code, true);
        throw;
    }
}
Profile Backend::Refresh(const Cancellation& cancel) {
    if (!SignedIn()) throw Failure(Error::AuthRequired);
    try {
        const auto retained = *credentials_;
        return Exchange("grant_type=refresh_token&client_id=" + std::string(ClientId) +
            "&refresh_token=" + UrlEncode(retained.refreshToken), nullptr, &retained, cancel);
    } catch (const Failure& e) { FailureCleanup(e.code, true); throw; }
}
bool Backend::EnsureAccess(const Cancellation& cancel) {
    if (!SignedIn()) throw Failure(Error::AuthRequired);
    const bool refresh = revalidateAccess_ || Now() + 60 >= expires_;
    if (refresh) Refresh(cancel);
    cancel.Check();
    return refresh;
}
void Backend::Device(std::string_view access, bool registration, const Cancellation& cancel) {
    auto request = Request(Target::Device, registration ? "POST" : "GET", std::string(AccountOrigin) + "/api/devices/session",
        access, registration ? "{}" : "", registration ? "application/json" : nullptr);
    request.headers["x-lume-device-id"] = store_->DeviceId();
    request.headers["x-lume-version"] = application_settings::CurrentVersion;
    const auto response = Send(std::move(request), cancel);
    if (response.status == 401) {
        // Refresh -> VerifyAccount checks active on the new token. A second 401
        // during that exchange is mapped to an error, never another refresh.
        Refresh(cancel);
        cancel.Check();
        return;
    }
    const auto j = StrictJson(response.body);
    if (!j.is_object() || !j.contains("ok") || j["ok"] != true || !j.contains("active") || !j["active"].is_boolean())
        throw Failure(Error::InvalidResponse);
    if (!j["active"].get<bool>()) throw Failure(Error::DeviceInactive);
}
void Backend::CheckDevice(const Cancellation& cancel) {
    try { if (!EnsureAccess(cancel)) Device(access_, false, cancel); }
    catch (const Failure& e) { FailureCleanup(e.code); throw; }
}
MembershipOrder Backend::CreateMembershipCheckout(std::string_view planId, const Cancellation& cancel,
                                                  const MembershipOrder* previous) {
    if (!MembershipAmountFen(planId)) throw Failure(Error::InvalidCommand);
    Json payload{{"planId", planId}};
    if (previous) {
        if (!ValidMembershipPaymentId(previous->paymentId) || !MembershipAmountFen(previous->planId))
            throw Failure(Error::InvalidCommand);
        payload["replacePaymentId"] = previous->paymentId;
    }
    try {
        EnsureAccess(cancel);
        auto request = Request(Target::MembershipCheckout, "POST",
            std::string(Issuer) + "/api/lume/membership/checkout", access_,
            payload.dump(), "application/json");
        request.maxResponse = 16 * 1024;
        const auto reply = Send(std::move(request), cancel);
        const auto response = StrictJson(reply.body);
        const bool conflict = reply.status == 409;
        if (conflict && (!response.contains("data") || !response["data"].is_object())) throw Failure(Error::Service);
        const auto plan = conflict ? Text(response["data"], "planId", 32) : std::string(planId);
        const auto& data = MembershipData(response, plan, conflict);
        const auto state = Text(data, "state", 32);
        MembershipOrder order{Text(data, "orderId", 256), Text(data, "paymentId", 100), plan, {}, state};
        if (previous && order.paymentId == previous->paymentId && plan != previous->planId)
            throw Failure(Error::InvalidResponse);
        if (state == "Paid") {
            if (previous && order.paymentId != previous->paymentId) throw Failure(Error::InvalidResponse);
            return order; // Verify via status, then refresh the bound profile.
        }
        if (state != "Created") throw Failure(Error::InvalidResponse);
        if (conflict) return order;
        auto codeUrl = Text(data, "codeUrl", 2048);
        // The opaque WeChat value is encoded as QR text. It is never navigated
        // to or fetched, and its exact spelling is preserved.
        if (codeUrl.find_first_of(" \t") != codeUrl.npos) throw Failure(Error::InvalidResponse);
        order.codeUrl = std::move(codeUrl);
        return order;
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
std::string Backend::MembershipCheckoutStatus(const MembershipOrder& order, const Cancellation& cancel) {
    if (!ValidMembershipPaymentId(order.paymentId) || !MembershipAmountFen(order.planId))
        throw Failure(Error::InvalidCommand);
    try {
        EnsureAccess(cancel);
        auto request = Request(Target::MembershipStatus, "GET",
            std::string(Issuer) + "/api/lume/membership/checkout-status?paymentId=" + order.paymentId, access_);
        request.maxResponse = 16 * 1024;
        const auto response = SendJson(std::move(request), cancel);
        const auto& data = MembershipData(response, order.planId);
        const auto state = Text(data, "state", 32);
        if (Text(data, "paymentId", 100) != order.paymentId ||
            (state != "Created" && state != "Paid" && state != "Canceled" && state != "Timeout" && state != "Error") ||
            !data.contains("vip") || !data["vip"].is_boolean() || (state == "Paid" && data["vip"] != true))
            throw Failure(Error::InvalidResponse);
        return state;
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
void Backend::RefreshMembershipProfile(const Cancellation& cancel) {
    try {
        EnsureAccess(cancel);
        // Read the same bound profile; a checkout response never grants
        // membership in the client or writes any local entitlement.
        auto record = GetAccount(access_, credentials_->subject, cancel);
        // Only membership changes here; avoid fetching an unchanged avatar
        // again or overwriting another account field from a background task.
        profile_->vip = record.profile.vip;
        profile_->vipExpiresAt = std::move(record.profile.vipExpiresAt);
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
// Send can refresh and replace credentials_; keep the expected subject alive
// across that request, including across the protected API's one retry.
Backend::Record Backend::GetAccount(std::string_view access, std::string subject, const Cancellation& cancel) {
    const auto j = SendJson(Request(Target::ProfileRead, "GET", std::string(Issuer) + "/api/get-account", access), cancel);
    return ParseAccount(j, subject);
}
Backend::Record Backend::ParseAccount(const Json& j, const std::string& subject) {
    if (j.value("status", "") != "ok" || !j.contains("data") || !j["data"].is_object()) throw Failure(Error::InvalidResponse);
    const auto& data = j["data"];
    Record record;
    record.profile.id = Text(data, "id", 512); record.owner = Text(data, "owner", 256); record.name = Text(data, "name", 256);
    if (record.profile.id != subject) throw Failure(Error::InvalidToken);
    record.profile.displayName = ProfileText(data, "displayName", 512);
    if (record.profile.displayName.empty() || Wide(record.profile.displayName).size() > 256) {
        // Accounts made on the email sign-up page have no display name and a
        // generated user name: show the part of the email before the @.
        const auto email = ProfileText(data, "email", 320);
        const auto local = email.substr(0, email.find('@'));
        record.profile.displayName = !local.empty() && Wide(local).size() <= 256 ? local : record.name;
    }
    if (Wide(record.profile.displayName).size() > 256) record.profile.displayName = record.profile.id;
    record.avatar = ProfileText(data, "avatar", 8192);
    if (record.avatar.empty()) record.avatar = ProfileText(data, "permanentAvatar", 8192);
    if (data.contains("properties") && data["properties"].is_object()) {
        const auto& props = data["properties"];
        if (props.contains("lume_vip")) {
            const auto& vip = props["lume_vip"];
            if (vip == true || (vip.is_string() && (vip == "true" || vip == "TRUE"))) record.profile.vip = true;
        }
        if (props.contains("lume_vip_expires_at")) {
            const auto& value = props["lume_vip_expires_at"];
            std::optional<std::int64_t> expiry;
            if (value.is_string()) expiry = ParseIsoTime(value.get<std::string>());
            else if (value.is_number_integer() && value >= 0 && value < 253402300800000LL) expiry = value.get<std::int64_t>();
            if (expiry) {
                record.profile.vipExpiresAt = IsoTime(*expiry);
                record.profile.vip = record.profile.vip && *expiry > Now() * 1000;
            } else record.profile.vip = false;
        }
    }
    return record;
}
std::string Backend::LoadAvatar(const std::string& url, const Cancellation& cancel) {
    cancel.Check();
    if (url.empty()) return {};
    auto image = FetchAvatar(*http_, url, cancel);
    if (image.bytes.empty()) return {};
    RememberAvatar(url, image.bytes);
    return DisplayImage(image);
}
Backend::AvatarRead Backend::PendingAvatarRead() const {
    return [transport = http_, url = pendingAvatar_](const Cancellation& cancel) {
        return FetchAvatar(*transport, url, cancel);
    };
}
void Backend::ApplyPendingAvatar(Avatar image, const Cancellation& cancel) {
    cancel.Check();
    if (!SignedIn() || pendingAvatar_.empty()) return;
    if (!image.bytes.empty()) {
        profile_->avatarUrl = DisplayImage(image);
        RememberAvatar(pendingAvatar_, image.bytes);
    }
    pendingAvatar_.clear();
}
void Backend::LoadPendingAvatar(const Cancellation& cancel) {
    if (!SignedIn() || pendingAvatar_.empty()) return;
    ApplyPendingAvatar(PendingAvatarRead()(cancel), cancel);
}
void Backend::UpdateColumn(const Record& record, const char* column, const std::string& value, const Cancellation& cancel) {
    const auto url = std::string(Issuer) + "/api/update-user?userId=" + UrlEncode(record.profile.id) + "&owner=" +
        UrlEncode(record.owner) + "&columns=" + column;
    const auto j = SendJson(Request(Target::ProfileWrite, "POST", url, access_, Json{
        {"id", record.profile.id}, {"owner", record.owner}, {"name", record.name}, {column, value}}.dump(), "application/json"), cancel);
    if (j.value("status", "") != "ok") throw Failure(Error::Service);
}
Profile Backend::UpdateName(std::string_view value, const Cancellation& cancel) {
    auto name = NormalizeName(value);
    try {
        if (!EnsureAccess(cancel)) Device(access_, false, cancel);
        auto record = GetAccount(access_, credentials_->subject, cancel);
        UpdateColumn(record, "displayName", name, cancel);
        record = GetAccount(access_, credentials_->subject, cancel);
        if (record.profile.displayName != name) throw Failure(Error::InvalidResponse);
        auto profile = std::move(record.profile);
        profile.avatarUrl = LoadAvatar(record.avatar, cancel);
        Save(*credentials_, cancel); CacheAccess(); pendingAvatar_.clear(); profile_ = profile;
        RememberDisplayName();
        return profile;
    } catch (const Failure& e) { FailureCleanup(e.code); throw; }
}
Profile Backend::UploadAvatar(Avatar avatar, const Cancellation& cancel) {
    const auto checked = ValidateAvatar(std::move(avatar.bytes));
    if (checked.mime != avatar.mime) throw Failure(Error::InvalidAvatar);
    try {
        if (!EnsureAccess(cancel)) Device(access_, false, cancel);
        auto record = GetAccount(access_, credentials_->subject, cancel);
        const auto ticket = SendJson(Request(Target::AvatarTicket, "POST", std::string(AccountOrigin) + "/api/avatar/upload-url",
            access_, Json{{"mimeType", checked.mime}, {"size", checked.bytes.size()}}.dump(), "application/json"), cancel);
        if (!ticket.contains("ok") || ticket["ok"] != true) throw Failure(Error::Service);
        auto upload = Text(ticket, "uploadUrl", 8192), remote = Text(ticket, "avatarUrl", 8192);
        if (!ValidTarget(Target::AvatarPut, "PUT", upload, false) || !ValidTarget(Target::AvatarGet, "GET", remote, false))
            throw Failure(Error::InvalidTarget);
        Send(Request(Target::AvatarPut, "PUT", upload, {}, std::string(checked.bytes.begin(), checked.bytes.end()), checked.mime.c_str()), cancel);
        UpdateColumn(record, "avatar", remote, cancel);
        record = GetAccount(access_, credentials_->subject, cancel);
        if (record.avatar != remote) throw Failure(Error::InvalidResponse);
        auto profile = record.profile; profile.avatarUrl = AvatarDataUrl(checked);
        Save(*credentials_, cancel); CacheAccess(); pendingAvatar_.clear(); profile_ = profile;
        RememberAvatar(remote, checked.bytes);
        RememberDisplayName();
        return profile;
    } catch (const Failure& e) { FailureCleanup(e.code); throw; }
}
WallpaperEngagement Backend::WallpaperStats(std::string_view id, const Cancellation& cancel,
    const Cancellation* accountCancellation) {
    CheckWallpaperId(id);
    try {
        cancel.Check();
        // Selection changes must not discard a rotated account refresh token.
        if (SignedIn()) EnsureAccess(accountCancellation ? *accountCancellation : cancel);
        cancel.Check();
        auto request = Request(Target::WallpaperStats, "GET",
            std::string(AccountOrigin) + "/api/wallpapers/stats?id=" + std::string(id), access_);
        request.maxResponse = 16 * 1024;
        const auto result = ParseEngagement(SendJson(std::move(request), cancel, accountCancellation));
        if (!SignedIn() && result.liked) throw Failure(Error::InvalidResponse);
        return result;
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
WallpaperEngagement Backend::SetWallpaperLike(std::string_view id, bool liked, const Cancellation& cancel,
    const Cancellation* accountCancellation) {
    CheckWallpaperId(id);
    try {
        cancel.Check();
        EnsureAccess(accountCancellation ? *accountCancellation : cancel);
        cancel.Check();
        auto request = Request(Target::WallpaperLike, "POST",
            std::string(AccountOrigin) + "/api/wallpapers/like", access_,
            Json{{"id", id}, {"liked", liked}}.dump(), "application/json");
        request.maxResponse = 16 * 1024;
        const auto result = ParseEngagement(SendJson(std::move(request), cancel, accountCancellation));
        if (result.liked != liked) throw Failure(Error::InvalidResponse);
        return result;
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
void Backend::RecordWallpaperDownload(std::string_view id, std::string_view source, const Cancellation& cancel) {
    ClaimWallpaperDownload(id, source, cancel, false);
}
std::string Backend::ClaimWallpaperDownload(std::string_view id, std::string_view source, const Cancellation& cancel,
                                            bool requestDelivery) {
    CheckWallpaperId(id);
    if (!WallpaperSource(source)) throw Failure(Error::InvalidTarget);
    try {
        if (SignedIn()) EnsureAccess(cancel);
        Json body{{"id", id}, {"sourceUrl", source}};
        if (requestDelivery) body["delivery"] = "vip-static-v1";
        auto request = Request(Target::WallpaperGrant, "POST",
            std::string(AccountOrigin) + "/api/wallpapers/grant", SignedIn() ? access_ : std::string{},
            body.dump(), "application/json");
        request.headers["x-lume-device-id"] = store_->DeviceId();
        request.maxResponse = 16 * 1024;
        const auto grant = SendJson(std::move(request), cancel);
        if (!grant.contains("ok") || grant["ok"] != true) throw Failure(Error::InvalidResponse);
        const auto ticket = Text(grant, "downloadUrl", 8192);
        if (!ValidTarget(Target::WallpaperTicket, "GET", ticket, false)) throw Failure(Error::InvalidTarget);
        auto claim = Request(Target::WallpaperTicket, "GET", ticket);
        claim.maxResponse = 16 * 1024;
        auto receipt = Send(std::move(claim), cancel);
        if (receipt.status != 302) throw Failure(Error::InvalidResponse);
        // A 302 already consumed the ticket. Ignore legacy or unrelated locations
        // without sending a second grant or disclosing the account credentials.
        if (requestDelivery && SignedIn() && wallpaper::IsMemberDeliveryUrl(receipt.location, source))
            return std::move(receipt.location);
        return {};
    } catch (const Failure& failure) { FailureCleanup(failure.code); throw; }
}
void Backend::AuthorizeWallpaperDownload(std::string_view id, std::string_view source, const Cancellation& cancel) {
    AuthorizeWallpaperDelivery(id, source, cancel, false);
}
std::string Backend::AuthorizeWallpaperDelivery(std::string_view id, std::string_view source, const Cancellation& cancel,
                                                bool requestDelivery) {
    CheckWallpaperId(id); if (!WallpaperSource(source)) throw Failure(Error::InvalidTarget);
    if (SignedIn()) EnsureAccess(cancel);
    cancel.Check();
    const auto now = Now();
    const auto day = (now + 8 * 3600) / 86400;
    const auto subject = SignedIn() ? credentials_->subject : std::string{};
    // Recheck expiry even when the access token has not needed a refresh.
    // The same account counter survives upgrades and both delivery routes.
    const bool paid = SignedIn() && profile_->vip && (profile_->vipExpiresAt.empty() ||
        ParseIsoTime(profile_->vipExpiresAt).value_or(0) > now * 1000);
    const auto limit = !SignedIn() ? GuestWallpaperTotalLimit :
        paid ? PaidWallpaperDailyLimit : SignedInWallpaperReservationLimit;
    store_->ReserveWallpaperDownload(day, subject, limit);
    // Consume the server grant before starting CDN media bytes; quota/network
    // failure is never downgraded to a post-download statistics warning.
    try { return ClaimWallpaperDownload(id, source, cancel, requestDelivery); }
    catch (...) {
        // No media has been admitted. Undo this local reservation only; never
        // pretend that an uncertain server ticket was refunded server-side.
        try { store_->ReleaseWallpaperDownload(day,subject); } catch (...) {}
        throw;
    }
}
}
