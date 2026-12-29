#include <iostream>
#include "apps/shell/account_session.h"
#include "core/account/backend.h"
#include "platform/windows/account/credentials.h"
#include "tests/unit/support/account_backend_fixture.h"
#include <objbase.h>
#include "unique_test_directory.h"
#include <fstream>
#include <cstdlib>
using namespace lume;
using namespace lume::account;
void Expect(bool ok, const char* why) { if (!ok) { std::cerr << why << '\n'; std::exit(1); } }
void Pump(unsigned milliseconds) {
    const auto end = GetTickCount64() + milliseconds;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 2, QS_ALLINPUT);
    } while (GetTickCount64() < end);
}
template<class F> void Until(F done, const char* why) {
    for (int i = 0; i < 300 && !done(); ++i) Pump(10);
    Expect(done(), why);
}
std::string Param(const std::string& url, const char* key) {
    auto begin = url.find(std::string(key) + "=");
    Expect(begin != std::string::npos, "authorization query"); begin += std::strlen(key) + 1;
    return url.substr(begin, url.find('&', begin) - begin);
}
struct StartupNetwork final : ITransport {
    testing::FixtureTransport auth;
    std::atomic<bool> offline{true};
    HttpResponse Send(const HttpRequest& request, const Cancellation& cancel) override {
        cancel.Check();
        if (offline && request.target == Target::Discovery) throw Failure(Error::Network);
        return auth.Send(request, cancel);
    }
};
void RestoringNameIsNotASession() {
    const auto folder = UniqueTestDirectory(std::filesystem::path(LUME_ACCOUNT_TEST_ARTIFACTS), "restore-label-");
    auto store = std::make_shared<platform::windows::account::DpapiCredentials>(folder.u8string());
    store->Save({"fixture-refresh", "fixture-user", "fixture-nonce"});
    auto http = std::make_shared<testing::FixtureTransport>();
    shell::AccountSessionOptions options;
    options.verification = true; options.credentials = store; options.transport = http;
    options.clock = [] { return 1000; };
    {
        shell::AccountSession first(GetModuleHandleW(nullptr), options, {});
        first.Restore();
        Until([&] { return first.SignedIn(); }, "first verified restore seeds the display label");
    }
    http->holdDevice = true;
    http->displayName = "Current Name";
    http->profileVip = false;
    shell::AccountSession next(GetModuleHandleW(nullptr), options, {});
    next.Restore();
    Until([&] { return next.RestoringDisplayName() == L"Fixture User" && http->deviceChecks == 2; },
        "saved label available before the device service responds");
    const auto pending = StrictJson(Utf8(next.State()));
    next.HandlePage({ui::AccountAction::MembershipCheckout, "monthly"});
    Expect(pending["profile"].is_null() && pending["status"] == "restoring" && !next.SignedIn() &&
        http->checkoutRequests == 0 && http->tokenRequests == 1, "label cannot authorize payment, reveal VIP or rotate a valid grant");
    http->holdDevice = false;
    Until([&] { return next.SignedIn(); }, "verified identity supersedes the cached name");
    const auto live = StrictJson(Utf8(next.State()));
    Expect(next.RestoringDisplayName().empty() && live["profile"]["displayName"] == "Current Name" &&
        live["profile"]["vip"] == false, "latest server identity and entitlement win");
    next.HandlePage({ui::AccountAction::Logout, {}});
    Until([&] { return !next.HasWork(); }, "logout after display-only recovery");
    Expect(next.RestoringDisplayName().empty() && !store->Load(), "no stale identity following logout");
}
void CachedAvatarIsOnlyADisplayHint() {
    const auto folder = UniqueTestDirectory(std::filesystem::path(LUME_ACCOUNT_TEST_ARTIFACTS), "restore-avatar-");
    auto store = std::make_shared<platform::windows::account::DpapiCredentials>(folder.u8string());
    auto http = std::make_shared<testing::FixtureTransport>();
    http->avatarUrl = "https://static.lumedesktop.com/lume-avatars/u/x.png";
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store;
    options.clock = [] { return 1000; };
    {
        Backend seed(http, store, options.clock);
        Cancellation cancel;
        seed.Login({"fixture-code", "fixture-nonce", "fixture-verifier"}, cancel);
        seed.LoadPendingAvatar(cancel);
        const auto saved = store->Load();
        Expect(http->avatarReads == 1 && saved && store->LoadDisplayAvatar(*saved).has_value(),
            "a verified image is saved to the account-bound display cache");
    }
    http->holdDevice = true;
    shell::AccountSession next(GetModuleHandleW(nullptr), options, {});
    next.Restore();
    Sleep(100); // Deliberately leave the hint message for DrainReady.
    next.DrainReady();
    Expect(!next.SignedIn() && !StrictJson(Utf8(next.State()))["profile"].is_object() &&
        next.RestoringAvatar().find("data:image/png;base64,") == 0,
        "the local image paints while identity is still unverified");
    http->holdDevice = false;
    Until([&] { return next.SignedIn(); }, "cached image identity finishes online verification");
    const auto state = StrictJson(Utf8(next.State()), 3 * MaxAvatarBytes);
    Expect(state["profile"]["avatarUrl"].get<std::string>().find("data:image/png;base64,") == 0 &&
        http->avatarReads == 1, "the matching cached image is reused after verification without another GET");
    next.HandlePage({ui::AccountAction::Logout, {}});
    Until([&] { return !next.HasWork(); }, "cached avatar logout drains");
    const Credentials primary{"fixture-refresh", "fixture-user", "fixture-nonce"};
    Expect(!store->Load() && !store->LoadDisplayAvatar(primary), "logout clears the avatar with its account");
    std::filesystem::remove_all(folder);
}
void MembershipExpiresWhileSignedIn() {
    auto http = std::make_shared<testing::FixtureTransport>();
    auto store = std::make_shared<testing::MemoryCredentials>();
    store->Save({"fixture-refresh", "fixture-user", "fixture-nonce"});
    const auto expiry = ParseIsoTime("2099-01-01T00:00:00.000Z").value() / 1000;
    http->now = expiry - 1;
    std::atomic<std::int64_t> now{http->now};
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store;
    options.clock = [&] { return now.load(); };
    std::vector<bool> changes;
    shell::AccountSession session(GetModuleHandleW(nullptr), options, [&](const std::wstring& text) {
        const auto snapshot = StrictJson(Utf8(text));
        if (snapshot["type"] == "account-state" && snapshot["status"] == "signed-in")
            changes.push_back(snapshot["profile"]["vip"].get<bool>());
    });
    session.Restore();
    Until([&] { return session.SignedIn(); }, "verified restore just before membership expiry");
    Expect(changes == std::vector<bool>{true}, "membership is active until its deadline");
    now = expiry;
    Expect(StrictJson(Utf8(session.State()))["profile"]["vip"] == false, "expired snapshot before next timer");
    Until([&] { return changes.size() == 2; }, "expiry notifies the account UI without a network refresh");
    Expect(!changes.back() && http->deviceChecks == 1, "expiry clears only the membership");
    now = expiry + 60;
    Until([&] { return http->deviceChecks == 2; }, "normal device checks continue after expiry");
    Pump(50);
    Expect(session.SignedIn() && changes == std::vector<bool>{true, false} && http->profileReads == 1,
        "cached device profile cannot restore or repeatedly expire the membership");
}
void RestoreAfterStartupNetworkFailure(bool manualRetry) {
    auto http = std::make_shared<StartupNetwork>();
    auto store = std::make_shared<testing::MemoryCredentials>();
    store->Save({"fixture-refresh", "fixture-user", "fixture-nonce"});
    std::atomic<std::int64_t> now{1000};
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store;
    options.clock = [&] { return now.load(); };
    unsigned attempts = 0;
    shell::AccountSession session(GetModuleHandleW(nullptr), options, [&](const std::wstring& text) {
        const auto snapshot = StrictJson(Utf8(text));
        if (snapshot["type"] != "account-state" || snapshot["status"] != "restoring") return;
        Expect(snapshot["profile"].is_null(), "restore must not publish an unverified offline profile");
        if (snapshot["busy"] == true) {
            ++attempts;
            Expect(snapshot["error"] == "", "a restore attempt must clear the previous error");
        }
    });
    const auto state = [&] { return StrictJson(Utf8(session.State())); };
    const auto retry = [&] { session.HandlePage({ui::AccountAction::RetryRestore, {}}); };
    session.Restore();
    Until([&] { return state()["busy"] == false; }, "first network failure reaches scheduled recovery");
    Expect(attempts == 1 && state()["status"] == "restoring" && state()["error"] == "" &&
        !session.SignedIn() && session.HasWork() && store->Load() && http->auth.tokenRequests == 0,
        "a single startup network failure stays quiet and retains the saved login");
    if (manualRetry) retry();
    else now = 1002;
    Until([&] { return state()["error"] == "network-unavailable"; }, "repeated startup failure is visible");
    Expect(attempts == 2 && state()["status"] == "restoring" && state()["busy"] == false && store->Load(),
        "offline recovery remains retryable without forcing a new login");
    http->offline = false;
    http->auth.hold = true;
    http->auth.invalidGrant = manualRetry;
    if (manualRetry) {
        retry();
    } else {
        now = 1011; Pump(1050);
        Expect(attempts == 2 && http->auth.tokenRequests == 0, "repeated network errors retain bounded backoff");
        now = 1012;
    }
    Until([&] { return http->auth.tokenRequests == 1; }, "reconnect reached the saved credential");
    Expect(attempts == 3 && state()["busy"] == true && state()["error"] == "" && !session.SignedIn(),
        "automatic and manual retry both clear the stale notice while pending");
    http->auth.hold = false;
    Until([&] { return state()["busy"] == false; }, "reconnect finished");
    if (manualRetry) {
        Expect(!session.HasWork() && state()["status"] == "signed-out" && state()["error"] == "auth-required" &&
            !store->Load(), "explicit grant rejection stops recovery and removes invalid credentials");
    } else {
        Expect(session.SignedIn() && state()["error"] == "" && store->Load(),
            "connectivity recovery restores the verified account without a browser");
    }
}
void ForegroundSignOutRetiresOrders(ui::AccountAction action, const std::wstring& avatarPath) {
    auto http = std::make_shared<testing::FixtureTransport>();
    auto store = std::make_shared<testing::MemoryCredentials>();
    store->Save({"fixture-refresh", "fixture-user", "fixture-nonce"});
    std::atomic<std::int64_t> now{1000};
    std::string authState;
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store;
    options.clock = [&] { return now.load(); };
    options.chooseAvatarFile = [&](HWND) -> std::optional<std::wstring> { return avatarPath; };
    options.openBrowser = [&](std::wstring_view url) {
        const auto browser = Utf8(url);
        http->nonce = Param(browser, "nonce");
        authState = Param(browser, "state");
        return true;
    };
    shell::AccountSession session(GetModuleHandleW(nullptr), options, {});
    const auto state = [&] { return StrictJson(Utf8(session.State())); };
    const auto payment = [&] { return StrictJson(Utf8(session.MembershipState())); };
    session.Restore();
    Until([&] { return session.SignedIn(); }, "first account restored");
    if (action == ui::AccountAction::UpdateName) {
        http->deviceUnavailable = true;
        now = 1060;
        Until([&] { return state()["error"] == "service-unavailable"; }, "device warning before a profile edit");
        http->deviceUnavailable = false;
        session.HandlePage({ui::AccountAction::UpdateName, "Saved Name"});
        Until([&] { return state()["busy"] == false; }, "save after recovery completes");
        Expect(state()["error"] == "" && state()["profile"]["displayName"] == "Saved Name",
            "old device warning must not turn a verified rename into a failed save");
    }
    session.HandlePage({ui::AccountAction::MembershipCheckout, "monthly"});
    Until([&] { return payment()["status"] == "pending"; }, "old account has a pending checkout");
    Expect(payment()["codeUrl"] != "", "old account has a payable code");
    http->invalidGrant = action == ui::AccountAction::Refresh;
    http->deviceInactive = action != ui::AccountAction::Refresh;
    session.HandlePage({action, action == ui::AccountAction::UpdateName ? "Rejected Name" : ""});
    Until([&] { return state()["status"] == "signed-out"; }, "foreground operation detects revocation");
    Expect(state()["error"] == (action == ui::AccountAction::Refresh ? "auth-required" : "device-inactive") &&
        !store->Load() && !session.HasWork() && payment()["status"] == "idle" && payment()["planId"] == "" &&
        payment()["codeUrl"] == "", "foreground sign-out must retire the old account and order");
    http->deviceInactive = false; http->invalidGrant = false;
    http->subject = "fixture-second-account";
    http->profileVip = false;
    session.HandlePage({ui::AccountAction::Login, {}});
    Expect(session.HandleCallback(Wide("lume://login?code=fixture-code&state=" + authState)), "next account callback");
    Until([&] { return session.SignedIn(); }, "next account login completes");
    Expect(state()["profile"]["id"] == "fixture-second-account" && payment()["status"] == "idle",
        "a different account cannot inherit the previous payment");
    session.HandlePage({ui::AccountAction::MembershipCheckout, "monthly"});
    Until([&] { return payment()["status"] == "pending"; }, "next account can purchase the same plan");
    Expect(http->checkoutRequests == 2 && StrictJson(http->Calls().back().body) == Json{{"planId", "monthly"}},
        "the next account starts its own checkout without an old replacement ID");
}
void CheckoutWhileRestoringAvatar() {
    auto http = std::make_shared<testing::FixtureTransport>();
    auto store = std::make_shared<testing::MemoryCredentials>();
    store->Save({"fixture-refresh", "fixture-user", "fixture-nonce"});
    http->avatarUrl = "https://static.lumedesktop.com/lume-avatars/u/x.png";
    http->holdAvatar = true;
    http->profileVip = false;
    std::atomic<std::int64_t> now{1000};
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store;
    options.clock = [&] { return now.load(); };
    shell::AccountSession session(GetModuleHandleW(nullptr), options, {});
    const auto state = [&] { return StrictJson(Utf8(session.State()), 3 * MaxAvatarBytes); };
    const auto payment = [&] { return StrictJson(Utf8(session.MembershipState())); };
    const auto select = [&](const char* plan) { session.HandlePage({ui::AccountAction::MembershipCheckout, plan}); };
    const auto withdraw = [&] { session.HandlePage({ui::AccountAction::MembershipCancelSwitch, {}}); };
    session.Restore();
    Until([&] { return session.SignedIn() && http->avatarReads == 1; }, "restore publishes before stalled avatar");
    Expect(state()["profile"]["avatarUrl"] == "" && !state()["busy"].get<bool>(), "private image URL never exposed");
    select("monthly");
    Until([&] { return payment()["status"] == "pending" && http->avatarReads == 2; }, "checkout preempts slow image then resumes it");
    http->holdAvatar = false;
    Until([&] { return state()["profile"]["avatarUrl"] != ""; }, "deferred avatar arrives after checkout");
    const auto oldCode = payment()["codeUrl"];
    select("monthly");
    Expect(payment()["status"] == "pending" && http->checkoutRequests == 1, "same plan keeps existing QR");
    http->holdStatus = true; now = 1004;
    Until([&] { return http->checkoutStatusRequests == 1; }, "payment poll started");
    select("yearly");
    Expect(payment()["status"] == "creating" && payment()["planId"] == "yearly" && payment()["codeUrl"] == "",
        "switch hides old code immediately while waiting for the poll");
    withdraw();
    Expect(payment()["status"] == "pending" && payment()["planId"] == "monthly" && payment()["codeUrl"] == oldCode,
        "closing while waiting for the poll restores only the undispatched original payment");
    const auto revision = payment()["revision"];
    http->holdStatus = false;
    Until([&] { return payment()["revision"] > revision; }, "original status poll continued after closing");
    Expect(http->checkoutRequests == 1 && payment()["status"] == "pending" && payment()["codeUrl"] == oldCode,
        "a late poll cannot dispatch the withdrawn switch");
    http->holdStatus = true; now = 1008;
    Until([&] { return http->checkoutStatusRequests == 2; }, "next poll started");
    select("lifetime");
    withdraw();
    select("yearly");
    http->holdStatus = false;
    Until([&] { return payment()["status"] == "pending"; }, "unpaid old plan can switch");
    Expect(payment()["codeUrl"] != oldCode && payment()["planId"] == "yearly" && http->checkoutRequests == 2 &&
        StrictJson(http->Calls().back().body) == Json{{"planId","yearly"},{"replacePaymentId","payment_lume_fixture"}},
        "switch identifies exactly the displayed old order and new plan");
    http->checkoutHttp = 503;
    select("monthly");
    withdraw();
    Expect(payment()["status"] == "creating" && payment()["codeUrl"] == "",
        "withdrawing an intent cannot undo a dispatched replacement");
    Until([&] { return payment()["status"] == "conflict"; }, "lost switch reply tracks old order without a payable code");
    Expect(payment()["codeUrl"] == "" && payment()["planId"] == "yearly" && !state()["profile"]["vip"].get<bool>(),
        "unknown outcome never restores stale QR or grants VIP");
    http->checkoutHttp = 409;
    select("monthly");
    Until([&] { return payment()["status"] == "conflict" && payment()["error"] == ""; }, "existing order metadata recovered");
    http->alreadyPaid = true; http->holdStatus = true;
    select("monthly");
    Until([&] { return payment()["status"] == "verifying" && http->checkoutStatusRequests == 3; }, "old payment requires status check");
    Expect(payment()["planId"] == "yearly" && payment()["codeUrl"] == "" && state()["profile"]["vip"] == false,
        "reported payment alone does not grant membership");
    http->profileVip = true; http->membershipState = 1; http->holdStatus = false;
    Until([&] { return payment()["status"] == "paid" && state()["profile"]["vip"] == true; }, "confirmed old order wins");
    http->checkoutHttp = 200; http->alreadyPaid = false; http->membershipState = 0;
    select("monthly");
    Until([&] { return payment()["status"] == "pending"; }, "new order after confirmation");
    http->holdStatus = true; now = 1012;
    Until([&] { return http->checkoutStatusRequests == 4; }, "poll before payment confirmation started");
    const auto attempts = http->checkoutRequests.load();
    select("yearly");
    withdraw();
    select("lifetime");
    http->membershipState = 1; http->holdStatus = false;
    Until([&] { return payment()["status"] == "paid"; }, "payment confirmed during deferred switch");
    Expect(payment()["planId"] == "monthly" && http->checkoutRequests == attempts,
        "settlement during poll cancels deferred switch without another checkout");
}
int main() {
    Expect(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "STA");
    RestoringNameIsNotASession();
    CachedAvatarIsOnlyADisplayHint();
    MembershipExpiresWhileSignedIn();
    RestoreAfterStartupNetworkFailure(false);
    RestoreAfterStartupNetworkFailure(true);
    CheckoutWhileRestoringAvatar();
    {
        shell::AccountSessionOptions options; options.verification = true;
        shell::AccountSession empty(GetModuleHandleW(nullptr), options, {});
        Expect(empty.Restore() && !empty.HasWork(), "verification no ports/credentials never prolongs zero-component exit");
        Expect(StrictJson(Utf8(empty.State()))["profile"].is_null(), "initial null profile");
    }
    auto http = std::make_shared<testing::FixtureTransport>();
    auto store = std::make_shared<testing::MemoryCredentials>();
    std::atomic<std::int64_t> now{1000};
    std::string browser;
    bool selectorFails = true;
    bool protocolWritable = true;
    int protocolCalls = 0, browserCalls = 0;
    const auto files = UniqueTestDirectory(std::filesystem::path(LUME_ACCOUNT_TEST_ARTIFACTS), "account-avatar-");
    const auto selectedFile = files / "selected.png";
    {
        const auto bytes = testing::Png();
        std::ofstream output(selectedFile, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    for (const auto action : {ui::AccountAction::Refresh, ui::AccountAction::UpdateName, ui::AccountAction::ChooseAvatar})
        ForegroundSignOutRetiresOrders(action, selectedFile.wstring());
    shell::AccountSessionOptions options;
    options.verification = true; options.transport = http; options.credentials = store; options.clock = [&] { return now.load(); };
    options.openBrowser = [&](std::wstring_view url) {
        ++browserCalls; browser = Utf8(url); http->nonce = Param(browser, "nonce"); return true;
    };
    options.ensureLoginProtocol = [&] { ++protocolCalls; return protocolWritable; };
    options.chooseAvatarFile = [&](HWND) -> std::optional<std::wstring> {
        if (selectorFails) throw Failure(Error::InvalidAvatar);
        return selectedFile.wstring();
    };
    {
        auto isolated = options;
        auto transport = std::make_shared<testing::FixtureTransport>();
        isolated.transport = transport;
        isolated.credentials = std::make_shared<testing::MemoryCredentials>();
        std::uint16_t port = 0;
        isolated.startLoginLoopback = [&] { return port; };
        std::string authorization;
        isolated.openBrowser = [&](std::wstring_view url) {
            authorization = Utf8(url);
            transport->nonce = Param(authorization, "nonce");
            return true;
        };
        shell::AccountSession remake(GetModuleHandleW(nullptr), isolated, {});
        remake.HandlePage({ui::AccountAction::Login, {}});
        Expect(!remake.HasWork() && authorization.empty() && protocolCalls == 0,
            "listener failure never opens browser or falls back to scheme registration");
        port = 53849;
        remake.HandlePage({ui::AccountAction::Login, {}});
        const std::string uri = "http://127.0.0.1:53849/login";
        Expect(protocolCalls == 0 && Param(authorization, "redirect_uri") == UrlEncode(uri),
            "loopback authorization bypasses protocol registration");
        Expect(remake.HandleCallback(Wide(uri + "?code=fixture-code&state=" + Param(authorization, "state"))),
            "listener callback accepted");
        Until([&] { return remake.SignedIn(); }, "loopback sign-in completes");
        bool exchanged = false;
        for (const auto& request : transport->Calls()) if (request.target == Target::Token)
            exchanged = Param(request.body, "redirect_uri") == UrlEncode(uri);
        Expect(exchanged, "token exchange uses exactly the authorization redirect");
        remake.HandlePage({ui::AccountAction::Logout, {}});
        Until([&] { return !remake.HasWork(); }, "loopback logout completes");
    }
    const auto thread = GetCurrentThreadId();
    std::vector<Json> snapshots;
    std::uint64_t membershipRevision = 0;
    shell::AccountSession session(GetModuleHandleW(nullptr), options, [&](const std::wstring& text) {
        Expect(GetCurrentThreadId() == thread, "Notify always UI thread");
        auto j = StrictJson(Utf8(text), 3 * MaxAvatarBytes);
        if (j["type"] == "membership-state") {
            Expect(j.size() == 8 && !j.contains("paymentId") && !j.contains("token") &&
                j["revision"] > membershipRevision, "membership snapshot exposes no token or payment ID");
            membershipRevision = j["revision"].get<std::uint64_t>();
            return;
        }
        Expect(j.size() == 7 && j["version"] == 1 && j["type"] == "account-state", "fixed snapshot keys");
        Expect((j["status"] == "signed-in") == !j["profile"].is_null(), "profile only in signed-in");
        Expect(text.find(L"fixture-access") == text.npos && text.find(L"fixture-refresh") == text.npos &&
            text.find(L"code_verifier") == text.npos && text.find(L"nonce") == text.npos, "no secrets in public state");
        if (!snapshots.empty()) Expect(j["revision"] > snapshots.back()["revision"], "monotonic revisions");
        snapshots.push_back(std::move(j));
    });
    auto state = [&] { return StrictJson(Utf8(session.State()), 3 * MaxAvatarBytes); };
    Expect(session.Restore(), "restore accepted");
    Until([&] { return !session.HasWork(); }, "empty restore completes");
    Expect(protocolCalls == 0 && browserCalls == 0, "constructor and restore do not register a scheme");
    protocolWritable = false;
    session.HandlePage({ui::AccountAction::Login, {}});
    Expect(protocolCalls == 1 && browserCalls == 0 && state()["status"] == "signed-out" && !session.HasWork(),
        "protocol write failure must not open browser or retain authorization");
    Expect(state()["error"] == "protocol-registration-failed", "safe protocol registration error");
    protocolWritable = true;
    session.HandlePage({ui::AccountAction::Login, {}});
    Expect(session.HasWork() && state()["status"] == "authorizing", "browser transaction keeps app alive");
    Expect(protocolCalls == 2 && browserCalls == 1, "protocol registration precedes browser");
    Expect(!session.HandleCallback(L"lume://login?code=x&state=wrong"), "invalid callback rejected in native layer");
    const auto callback = [&] { return Wide("lume://login?code=fixture-code&state=" + Param(browser, "state")); };
    http->profileVip = false;
    Expect(session.HandleCallback(callback()), "matched callback queued");
    Until([&] { return state()["status"] == "signed-in" && !state()["busy"].get<bool>(); }, "login result delivered");
    Expect(state()["profile"].size() == 5 && session.HasWork(), "public profile schema and signed-in keepalive");
    const auto membership = [&] { return StrictJson(Utf8(session.MembershipState())); };
    session.HandlePage({ui::AccountAction::MembershipCheckout, "monthly"});
    session.HandlePage({ui::AccountAction::MembershipCheckout, "yearly"});
    Until([&] { return membership()["status"] == "pending"; }, "signed-in checkout creates payable QR");
    Expect(http->checkoutRequests == 1 && membership()["planId"] == "monthly" && !state()["profile"]["vip"].get<bool>(),
        "duplicate checkout is suppressed and QR alone does not open VIP");
    http->membershipStatusHttp = 503; now = 1004;
    Until([&] { return membership()["status"] == "pending" && membership()["error"] == "service-unavailable"; },
        "transient status failure keeps the same pending order");
    http->membershipStatusHttp = 200;
    http->membershipState = 1;
    http->profileVip = true;
    http->profileUnavailable = true;
    now = 1012;
    Until([&] { return membership()["status"] == "paid"; }, "timer verifies payment success even if profile read fails");
    Expect(state()["profile"]["vip"] == false && membership()["codeUrl"] == "" && membership()["error"] == "service-unavailable",
        "paid order removes QR while profile sync failure does not grant a local badge");
    http->profileUnavailable = false;
    // The pending query was already retried once above, so profile sync keeps
    // the same backoff and retries in 16 seconds.
    now = 1028;
    Until([&] { return membership()["error"] == ""; }, "paid account profile sync retries automatically");
    Expect(state()["profile"]["vip"] == true && membership()["codeUrl"] == "" && membership()["error"] == "",
        "only verified server profile upgrade enables VIP, and paid QR is removed");
    session.HandlePage({ui::AccountAction::MembershipCheckout, "yearly"});
    Until([&] { return membership()["status"] == "pending"; }, "may create a new order after final state");
    http->membershipState = 2; now = 1032;
    Until([&] { return membership()["status"] == "timeout"; }, "verified timeout stops and clears QR");
    Expect(membership()["codeUrl"] == "", "no payable QR after timeout");
    Expect(!session.HandleCallback(callback()), "consumed callback rejected");
    session.HandlePage({ui::AccountAction::UpdateName, "Updated Name"});
    Until([&] { return !state()["busy"].get<bool>(); }, "profile update completes");
    Expect(state()["profile"]["displayName"] == "Updated Name", "session dispatches native profile update");
    session.HandlePage({ui::AccountAction::ChooseAvatar, {}});
    Expect(!state()["busy"].get<bool>() && state()["error"] == "invalid-avatar", "selector failure must release busy state");
    selectorFails = false;
    session.HandlePage({ui::AccountAction::ChooseAvatar, {}});
    Until([&] { return !state()["busy"].get<bool>(); }, "selected file upload completes");
    Expect(state()["profile"]["avatarUrl"].get<std::string>().find("data:image/png;base64,") == 0,
        "native selected file read, byte validation, ticket, PUT, profile update reaches snapshot");
    session.HandlePage({ui::AccountAction::MembershipCheckout, "monthly"});
    Until([&] { return membership()["status"] == "pending"; }, "next checkout holds a live QR before device eviction");
    http->deviceInactive = true; now = 1093;
    Until([&] { return state()["status"] == "signed-out"; }, "minute device timer invalidates session");
    Expect(state()["error"] == "device-inactive" && !store->Load() && !session.HasWork(), "device logout clears keepalive and credentials");
    Expect(membership()["status"] == "idle" && membership()["codeUrl"] == "", "device eviction drops previous account QR");
    http->deviceInactive = false; store->failSave = true;
    session.HandlePage({ui::AccountAction::Login, {}}); session.HandleCallback(callback());
    Until([&] { return !state()["busy"].get<bool>(); }, "failed-save callback completes");
    Expect(state()["status"] == "signed-out" && state()["error"] == "storage-failed", "save failure cannot report success");
    store->failSave = false;
    http->hold = true; http->ignoreCancellation = true;
    const auto requests = http->tokenRequests.load();
    session.HandlePage({ui::AccountAction::Login, {}}); session.HandleCallback(callback());
    Until([&] { return http->tokenRequests > requests; }, "held token request started");
    session.HandlePage({ui::AccountAction::Logout, {}});
    const auto logoutRevision = state()["revision"].get<std::uint64_t>();
    Expect(state()["status"] == "signed-out" && !store->Load(), "logout immediately removes public and stored account");
    http->hold = false;
    Until([&] { return !session.HasWork(); }, "logout queue drains");
    Expect(state()["error"] == "local-logout" && !store->Load(), "local logout explicitly labeled");
    for (const auto& j : snapshots) if (j["revision"].get<std::uint64_t>() > logoutRevision)
        Expect(j["status"] != "signed-in", "late generation cannot resurrect");
    const auto saveCount = store->saves.load();
    session.HandlePage({ui::AccountAction::Login, {}}); session.HandleCallback(callback());
    // Do not pump the UI: credential save can finish before the posted result is consumed.
    for (int i = 0; i < 400 && store->saves == saveCount; ++i) Sleep(5);
    Expect(store->saves > saveCount, "worker committed before UI notification fixture");
    session.HandlePage({ui::AccountAction::CancelLogin, {}});
    Expect(!store->Load(), "cancel pending delivery clears just-committed credentials");
    Until([&] { return !session.HasWork(); }, "cancel cleanup drains");
    Expect(state()["status"] == "signed-out", "cancel cannot deliver pending signed-in result");
    http->hold = true;
    const auto beforeShutdown = http->tokenRequests.load();
    session.HandlePage({ui::AccountAction::Login, {}}); session.HandleCallback(callback());
    Until([&] { return http->tokenRequests > beforeShutdown; }, "uncooperative port running");
    const auto start = GetTickCount64(); session.Shutdown();
    Expect(GetTickCount64() - start < 500 && !session.HasWork(), "shutdown bounded even for broken injected port");
    const auto notifications = snapshots.size();
    http->hold = false; Pump(200);
    Expect(snapshots.size() == notifications && !store->Load(), "detached stale worker cannot access UI or save credentials");
    session.HandlePage({ui::AccountAction::Login, {}});
    Expect(!session.HasWork(), "shutdown cannot be reversed");
    std::filesystem::remove_all(files);
    CoUninitialize();
    std::cout << "account session UI thread, timer, cancellation, bounded shutdown passed\n";
}
