#include "apps/shell/account_session.h"
#include "core/account/backend.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "platform/windows/account/avatar.h"
#include "platform/windows/account/credentials.h"
#include "platform/windows/account/http.h"
#include "platform/windows/account/protocol_registration.h"
#include <shellapi.h>
#include <chrono>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <utility>

namespace lume::shell {
using namespace account;
namespace native = platform::windows::account;
namespace {
constexpr UINT ResultMessage = WM_APP + 0x3a1;
constexpr UINT_PTR TickTimer = 1;
constexpr wchar_t WindowClass[] = L"Lume.Native.AccountSession.v1";
enum class Operation { Restore, RestoreHint, Login, Refresh, Name, Avatar, LoadAvatar, Device, Logout, WallpaperStats, WallpaperLike, WallpaperDownload,
    WallpaperAuthorize, MembershipCheckout, MembershipStatus, MembershipProfile };
bool SelectedOperation(Operation operation) {
    return operation == Operation::WallpaperStats || operation == Operation::WallpaperLike;
}
bool WallpaperOperation(Operation operation) {
    return SelectedOperation(operation) || operation == Operation::WallpaperDownload || operation == Operation::WallpaperAuthorize;
}
bool MembershipOperation(Operation operation) {
    return operation == Operation::MembershipCheckout || operation == Operation::MembershipStatus ||
        operation == Operation::MembershipProfile;
}
struct Task {
    Operation operation = Operation::Restore;
    std::uint64_t generation = 0;
    std::shared_ptr<Cancellation> cancel;
    std::shared_ptr<Cancellation> selectionCancel;
    Grant grant;
    std::string value;
    std::wstring path;
    Error completionError = Error::LocalLogout;
    std::uint64_t selection = 0;
    std::string source;
    std::optional<Avatar> image;
    MembershipOrder membership;
    bool liked = false;
    bool requestDelivery = false;
    std::uint64_t request = 0;
};
struct Result {
    Operation operation = Operation::Restore;
    std::uint64_t generation = 0;
    Error error = Error::None;
    std::optional<Profile> profile;
    std::uint64_t selection = 0;
    std::string id;
    std::string avatarHint;
    std::string deliveryUrl;
    std::optional<WallpaperEngagement> engagement;
    MembershipOrder membership;
    std::uint64_t request = 0;
};
bool SameProfile(const Profile& left, const Profile& right) {
    return left.id == right.id && left.displayName == right.displayName && left.avatarUrl == right.avatarUrl &&
        left.vip == right.vip && left.vipExpiresAt == right.vipExpiresAt;
}
bool Retryable(Error error) {
    return error == Error::Network || error == Error::Service || error == Error::InvalidResponse;
}
unsigned DevicePollSplay(const std::string& storageDirectory) {
    // Spread the first background check across clients without waiting longer
    // than 60 seconds after a verified login. This hash is local only.
    std::uint32_t hash = 2166136261u;
    for (const auto ch : storageDirectory) hash = (hash ^ static_cast<unsigned char>(ch)) * 16777619u;
    wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(computer, &length))
        for (DWORD i = 0; i < length; ++i) hash = (hash ^ static_cast<unsigned>(computer[i])) * 16777619u;
    return hash % 6;
}
struct Worker {
    std::mutex mutex;
    std::condition_variable cv, finished;
    std::deque<Task> tasks;
    std::deque<Result> results;
    bool stop = false, done = false;
    HWND window = nullptr;
    std::shared_ptr<Cancellation> running;
    std::shared_ptr<Cancellation> imageRead;
    bool loadingAvatar = false;
    std::shared_ptr<ITransport> transport;
    std::shared_ptr<ICredentials> credentials;
    Clock clock;
};
// Called with the queue locked. At most one short-lived unauthenticated
// transfer can overlap the account worker. Only that worker updates Backend.
bool StartImageRead(const std::shared_ptr<Worker>& shared, const Backend& backend,
                    const Task& task, std::future<void>& transfer) {
    if (task.image || !backend.HasPendingAvatar() || !shared->transport->SupportsConcurrentGet() ||
        (transfer.valid() && transfer.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return false;
    try {
        transfer = std::async(std::launch::async,
            [shared, read = backend.PendingAvatarRead(), cancel = task.cancel, generation = task.generation] {
                Task completed;
                completed.operation = Operation::LoadAvatar;
                completed.generation = generation;
                completed.cancel = cancel;
                try { completed.image = read(*cancel); }
                catch (...) { completed.image.emplace(); }
                std::lock_guard lock(shared->mutex);
                shared->imageRead.reset();
                if (shared->stop || cancel->Cancelled()) return;
                shared->tasks.push_front(std::move(completed));
                shared->cv.notify_one();
            });
    } catch (const std::system_error&) { return false; }
    shared->imageRead = task.cancel;
    return true;
}
void Run(const std::shared_ptr<Worker>& shared) {
    Backend backend(shared->transport, shared->credentials, shared->clock);
    std::future<void> imageTransfer;
    for (;;) {
        Task task;
        {
            std::unique_lock lock(shared->mutex);
            shared->cv.wait(lock, [&] { return shared->stop || !shared->tasks.empty(); });
            if (shared->stop) break;
            task = std::move(shared->tasks.front()); shared->tasks.pop_front();
            if (task.operation == Operation::LoadAvatar && StartImageRead(shared, backend, task, imageTransfer)) continue;
            shared->running = task.cancel;
            shared->loadingAvatar = task.operation == Operation::LoadAvatar && !task.image;
        }
        Result result; result.operation = task.operation; result.generation = task.generation;
        result.selection = task.selection; result.id = task.value;
        result.request = task.request;
        try {
            task.cancel->Check();
            switch (task.operation) {
            case Operation::Restore:
                backend.Restore(*task.cancel, [&](std::string name, std::string avatar) {
                    std::lock_guard lock(shared->mutex);
                    if (shared->stop || !shared->window || task.cancel->Cancelled()) return;
                    Result hint;
                    hint.operation = Operation::RestoreHint;
                    hint.generation = task.generation;
                    hint.id = std::move(name);
                    hint.avatarHint = std::move(avatar);
                    shared->results.push_back(std::move(hint));
                    PostMessageW(shared->window, ResultMessage, 0, 0);
                });
                break;
            case Operation::RestoreHint: break; // A result only, never scheduled.
            case Operation::Login: backend.Login(task.grant, *task.cancel); break;
            case Operation::Refresh: backend.Refresh(*task.cancel); break;
            case Operation::Name: backend.UpdateName(task.value, *task.cancel); break;
            case Operation::Avatar: backend.UploadAvatar(native::ReadAvatarFile(task.path, *task.cancel), *task.cancel); break;
            case Operation::LoadAvatar:
                if (task.image) backend.ApplyPendingAvatar(std::move(*task.image), *task.cancel);
                else backend.LoadPendingAvatar(*task.cancel);
                break;
            case Operation::Device: backend.CheckDevice(*task.cancel); break;
            case Operation::Logout: backend.Logout(); result.error = task.completionError; break;
            case Operation::WallpaperStats:
                result.engagement = backend.WallpaperStats(task.value, *task.selectionCancel, task.cancel.get()); break;
            case Operation::WallpaperLike:
                result.engagement = backend.SetWallpaperLike(task.value, task.liked, *task.selectionCancel, task.cancel.get()); break;
            case Operation::WallpaperDownload: backend.RecordWallpaperDownload(task.value, task.source, *task.cancel); break;
            case Operation::WallpaperAuthorize:
                result.deliveryUrl = backend.AuthorizeWallpaperDelivery(task.value, task.source, *task.cancel, task.requestDelivery);
                break;
            case Operation::MembershipCheckout:
                result.membership = backend.CreateMembershipCheckout(task.value, *task.cancel,
                    task.membership.paymentId.empty() ? nullptr : &task.membership);
                break;
            case Operation::MembershipStatus:
                result.membership.state = backend.MembershipCheckoutStatus(task.membership, *task.cancel);
                if (result.membership.state == "Paid") backend.RefreshMembershipProfile(*task.cancel);
                break;
            case Operation::MembershipProfile: backend.RefreshMembershipProfile(*task.cancel); break;
            }
            task.cancel->Check();
        } catch (const Failure& failure) { result.error = failure.code; }
        catch (...) { result.error = Error::InvalidResponse; }
        result.profile = backend.Current();
        {
            std::lock_guard lock(shared->mutex);
            shared->running.reset();
            shared->loadingAvatar = false;
            // Never post to a destroyed/reused HWND. Shutdown disconnects under this lock.
            if (!shared->stop && !task.cancel->Cancelled() && shared->window) {
                shared->results.push_back(std::move(result));
                PostMessageW(shared->window, ResultMessage, 0, 0);
                if ((task.operation == Operation::Restore || task.operation == Operation::Login) &&
                    backend.HasPendingAvatar()) {
                    Task image;
                    image.operation = Operation::LoadAvatar;
                    image.generation = task.generation;
                    image.cancel = std::make_shared<Cancellation>();
                    shared->tasks.push_back(std::move(image));
                }
            }
        }
    }
    if (imageTransfer.valid()) imageTransfer.wait();
    {
        std::lock_guard lock(shared->mutex);
        shared->done = true;
    }
    shared->finished.notify_all();
}
bool OpenBrowser(std::wstring_view url) {
    if (!ValidAuthorizationUrl(Utf8(url))) return false;
    const std::wstring copy(url);
    SHELLEXECUTEINFOW execute{}; execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    execute.lpVerb = L"open"; execute.lpFile = copy.c_str(); execute.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&execute) != FALSE;
}
}
struct AccountSession::Impl {
    explicit Impl(HINSTANCE instance, AccountSessionOptions value, Notify callback)
        : options(std::move(value)), notify(std::move(callback)), uiThread(GetCurrentThreadId()) {
        if (!options.clock) options.clock = UnixNow;
        disabled = options.verification && (!options.transport || !options.credentials);
        if (!options.verification) {
            if (!options.transport) options.transport = std::make_shared<native::WinHttpTransport>();
            if (!options.credentials) options.credentials = std::make_shared<native::DpapiCredentials>(options.storageDirectory);
            if (!options.openBrowser) options.openBrowser = OpenBrowser;
            if (!options.chooseAvatarFile) options.chooseAvatarFile = native::ChooseAvatarFile;
            if (!options.startLoginLoopback && !options.ensureLoginProtocol)
                options.ensureLoginProtocol = [] { return native::EnsureLoginProtocol(); };
            pollSplay = DevicePollSplay(options.storageDirectory);
        }
        instance = instance ? instance : GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = Procedure; wc.hInstance = instance; wc.lpszClassName = WindowClass;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw Failure(Error::Service);
        window = CreateWindowExW(0, WindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, this);
        if (!window) throw Failure(Error::Service);
    }
    ~Impl() { Shutdown(); }
    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self) {
            try {
                if (message == ResultMessage) { self->Drain(); return 0; }
                if (message == WM_TIMER && wparam == TickTimer) { self->Tick(); return 0; }
            } catch (...) {
                if (!self->closed) { self->error = Error::Service; self->Publish(); }
            }
        }
        if (message == WM_NCDESTROY) SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    bool OnUiThread() const { return GetCurrentThreadId() == uiThread; }
    Error VisibleError() const {
        return error == Error::None && SignedIn() && !busy ? deviceError : error;
    }
    bool ActiveVip() const {
        return SignedIn() && profile->vip && (profile->vipExpiresAt.empty() ||
            ParseIsoTime(profile->vipExpiresAt).value_or(0) > options.clock() * 1000);
    }
    std::wstring State() const { return State(ActiveVip()); }
    std::wstring State(bool vip) const {
        Json publicProfile = nullptr;
        if (status == "signed-in" && profile) publicProfile = {
            {"id", profile->id}, {"displayName", profile->displayName}, {"avatarUrl", profile->avatarUrl},
            {"vip", vip}, {"vipExpiresAt", profile->vipExpiresAt}};
        return Wide(Json{{"version", 1}, {"type", "account-state"}, {"revision", revision},
            {"status", status}, {"busy", busy}, {"error", ErrorCode(VisibleError())}, {"profile", publicProfile}}.dump());
    }

    bool SignedIn() const { return status == "signed-in" && profile.has_value(); }
    std::wstring MembershipState() const {
        const auto& plan = queuedPlan.empty() ? membershipPlan : queuedPlan;
        return Wide(Json{{"version", 1}, {"type", "membership-state"}, {"revision", membershipRevision},
            {"status", queuedPlan.empty() ? membershipStatus : "creating"}, {"planId", plan},
            {"amountFen", MembershipAmountFen(plan)},
            {"codeUrl", membershipStatus == "pending" && queuedPlan.empty() ? membership.codeUrl : ""},
            {"error", ErrorCode(membershipError)}}.dump());
    }
    void PublishMembership() {
        if (closed) return;
        ++membershipRevision;
        if (notify) { try { notify(MembershipState()); } catch (...) {} }
    }
    void ResetMembership() {
        const bool changed = membershipStatus != "idle";
        membership = {}; membershipPlan.clear(); queuedPlan.clear(); membershipStatus = "idle"; membershipError = Error::None;
        nextMembershipCheck = 0; membershipFailures = 0; membershipTaskPending = false;
        if (changed) PublishMembership();
    }
    bool TrackingOrder() const {
        return membershipStatus == "pending" || membershipStatus == "conflict" || membershipStatus == "verifying";
    }
    void StartCheckout(std::string plan) {
        // Never display or reuse the previous QR after attempting a switch:
        // even a lost response may mean the provider already closed it.
        membership.codeUrl.clear();
        membershipPlan = std::move(plan);
        membershipStatus = "creating";
        membershipError = Error::None;
        membershipFailures = 0; nextMembershipCheck = 0;
        membershipTaskPending = true;
        Task task; task.operation = Operation::MembershipCheckout; task.value = membershipPlan;
        task.membership = membership;
        Enqueue(std::move(task));
        PublishMembership();
    }
    void CheckMembership() {
        if (!SignedIn() || disabled || busy || membershipTaskPending) return;
        Task task;
        if (TrackingOrder()) {
            task.operation = Operation::MembershipStatus; task.membership = membership;
        } else if (membershipStatus == "paid" && membershipError != Error::None) {
            task.operation = Operation::MembershipProfile;
        } else return;
        nextMembershipCheck = 0;
        membershipTaskPending = true;
        Enqueue(std::move(task));
    }
    void CompleteMembership(Result& result) {
        membershipTaskPending = false;
        if (profile && !result.profile) {
            CancelWork(); busy = false; profile.reset(); status = "signed-out"; error = result.error; Publish(); return;
        }
        if (profile && result.profile && !SameProfile(*profile, *result.profile)) {
            profile = std::move(result.profile);
            Publish();
            if (closed || result.generation != generation) return;
        }
        // Publishing the profile may synchronously dismiss the dialog. Only
        // consume the requested plan after the UI has had a chance to withdraw it.
        auto requested = std::exchange(queuedPlan, {});
        membershipError = result.error;
        if (result.operation == Operation::MembershipCheckout) {
            if (result.error == Error::None) {
                membership = std::move(result.membership);
                membershipPlan = membership.planId;
                membershipStatus = membership.state == "Paid" ? "verifying" :
                    membership.codeUrl.empty() ? "conflict" : "pending";
            } else if (!membership.paymentId.empty()) {
                membershipPlan = membership.planId;
                membershipStatus = "conflict";
            } else membershipStatus = "error";
        } else if (result.operation == Operation::MembershipStatus) {
            const auto& state = result.membership.state;
            // A user can select a different plan while a timer query is
            // already in flight. A completed payment must win that race.
            if (!requested.empty() && !busy && result.error == Error::None &&
                (state == "Created" || state == "Timeout")) {
                StartCheckout(std::move(requested));
                return;
            }
            if (state == "Paid") {
                membershipStatus = "paid";
                if (membershipError == Error::None && (!profile || !profile->vip)) membershipError = Error::Service;
            } else if (state == "Canceled") membershipStatus = "canceled";
            else if (state == "Timeout") membershipStatus = "timeout";
            else if (state == "Error") membershipStatus = "error";
        } else if (membershipError == Error::None && (!profile || !profile->vip)) membershipError = Error::Service;
        if (TrackingOrder()) {
            membershipFailures = result.error == Error::None ? 0 : std::min(membershipFailures + 1, 3u);
            const bool verifyNow = result.operation == Operation::MembershipCheckout && membershipStatus == "verifying";
            nextMembershipCheck = options.clock() + (verifyNow ? 0u : 4u << membershipFailures);
            if (verifyNow) CheckMembership();
        } else if (membershipStatus == "paid" && membershipError != Error::None && membershipFailures < 3) {
            nextMembershipCheck = options.clock() + (4u << ++membershipFailures);
        }
        if (membershipStatus != "pending") membership.codeUrl.clear();
        if (!TrackingOrder() && membershipStatus != "timeout") membership = {};
        PublishMembership();
    }
    std::wstring WallpaperState() const {
        return Wide(Json{{"version", 1}, {"type", "wallpaper-engagement-state"}, {"revision", engagementRevision},
            {"id", engagementId}, {"status", engagementStatus},
            {"likes", engagement ? Json(engagement->likes) : Json(nullptr)},
            {"downloads", engagement ? Json(engagement->downloads) : Json(nullptr)},
            {"liked", SignedIn() && engagement && engagement->liked},
            {"canLike", SignedIn() && engagementStatus == "ready"},
            {"busy", engagementBusy}, {"error", engagementError}}.dump());
    }
    void PublishEngagement() {
        if (closed) return;
        ++engagementRevision;
        if (notify) { try { notify(WallpaperState()); } catch (...) {} }
    }
    void PublishRecordingNotice(const std::string& id, const std::string& code) {
        if (closed || !notify) return;
        try { notify(Wide(Json{{"version", 1}, {"type", "wallpaper-engagement-notice"},
            {"id", id}, {"error", code}}.dump())); } catch (...) {}
    }
    void CancelSelected() {
        ++selectionGeneration;
        if (selectedCancellation) selectedCancellation->Cancel();
        selectedCancellation.reset();
        if (worker) {
            std::lock_guard lock(worker->mutex);
            for (auto& task : worker->tasks) if (SelectedOperation(task.operation)) task.cancel->Cancel();
            worker->tasks.erase(std::remove_if(worker->tasks.begin(), worker->tasks.end(),
                [](const Task& task) { return SelectedOperation(task.operation); }), worker->tasks.end());
        }
        engagement.reset(); engagementBusy = engagementWriting = false; engagementError.clear();
        engagementStatus = engagementId.empty() ? "idle" : "loading";
    }
    void StartStats() {
        CancelSelected();
        if (engagementId.empty()) { PublishEngagement(); return; }
        if (disabled) {
            engagementStatus = "failed"; engagementError = "WALLPAPER_STATS_UNAVAILABLE"; PublishEngagement(); return;
        }
        engagementBusy = true;
        Task task; task.operation = Operation::WallpaperStats; task.value = engagementId;
        task.selection = selectionGeneration;
        selectedCancellation = task.selectionCancel = std::make_shared<Cancellation>();
        Enqueue(std::move(task)); PublishEngagement();
    }
    void SyncEngagementAccount() {
        const auto identity = SignedIn() ? profile->id : std::string{};
        if (identity == engagementAccount && engagementAccountGeneration == generation) return;
        engagementAccount = identity; engagementAccountGeneration = generation;
        CancelSelected();
        if (!engagementId.empty()) StartStats();
    }
    void HandleWallpaper(const ui::WallpaperPageCommand& command) {
        if (closed || !OnUiThread()) return;
        if (command.action == ui::WallpaperAction::EndStats) {
            engagementId.clear(); CancelSelected(); PublishEngagement(); return;
        }
        if (!wallpaper::IsSafeWallpaperId(command.id)) return;
        if (command.action == ui::WallpaperAction::Stats) {
            engagementId = command.id; StartStats(); return;
        }
        if (command.action != ui::WallpaperAction::Like || command.id != engagementId || engagementBusy) return;
        if (!SignedIn()) {
            engagementError = "WALLPAPER_AUTH_REQUIRED"; PublishEngagement(); return;
        }
        if (engagementStatus != "ready" || !engagement || disabled) return;
        SubmitLike(command.flag);
    }
    bool SetWallpaperLike(std::string id, bool liked) {
        if (closed || !OnUiThread() || disabled || !SignedIn() || engagementWriting ||
            !wallpaper::IsSafeWallpaperId(id)) return false;
        engagementId = std::move(id);
        CancelSelected();
        SubmitLike(liked);
        return true;
    }
    void SubmitLike(bool liked) {
        engagementBusy = engagementWriting = true;
        engagementError.clear();
        Task task; task.operation = Operation::WallpaperLike; task.value = engagementId; task.liked = liked;
        task.selection = selectionGeneration;
        selectedCancellation = task.selectionCancel = std::make_shared<Cancellation>();
        Enqueue(std::move(task)); PublishEngagement();
    }
    void RecordWallpaperDownload(std::string id, std::string source) {
        if (closed || !OnUiThread() || disabled || !wallpaper::IsSafeWallpaperId(id)) return;
        if (recordsPending >= 16) { PublishRecordingNotice(id, "WALLPAPER_DOWNLOAD_STATS_FAILED"); return; }
        ++recordsPending;
        Task task; task.operation = Operation::WallpaperDownload; task.value = std::move(id); task.source = std::move(source);
        Enqueue(std::move(task));
    }
    void Authorize(std::string id, std::string source, bool requestDelivery, WallpaperDelivery completed) {
        if (!completed) return;
        if (closed || !OnUiThread() || disabled || !wallpaper::IsSafeWallpaperId(id)) {
            completed("WALLPAPER_DOWNLOAD_AUTHORIZATION", {}); return;
        }
        if (downloadAuthorizations.size() >= 16) { completed("WALLPAPER_BUSY", {}); return; }
        Task task; task.operation = Operation::WallpaperAuthorize; task.value = std::move(id); task.source = std::move(source);
        task.requestDelivery = requestDelivery;
        task.request = ++nextDownloadAuthorization;
        downloadAuthorizations.emplace(task.request, std::move(completed));
        Enqueue(std::move(task));
    }
    void Publish() {
        if (closed) return;
        ++revision;
        if (window) {
            if (busy || transaction.active || profile || restoreRetryAt) SetTimer(window, TickTimer, 1000, nullptr);
            else KillTimer(window, TickTimer);
        }
        if (notify) {
            publishedVip = ActiveVip();
            auto state = State(publishedVip);
            try { notify(state); } catch (...) {}
        }
        SyncEngagementAccount();
    }
    void CancelWork(bool forgetCredentials = true) {
        ++generation;
        restoringName.clear();
        restoringAvatar.clear();
        ResetMembership();
        restoreRetryAt=0;restoreFailures=0;
        auto cancelled = std::move(downloadAuthorizations); downloadAuthorizations.clear();
        for (auto& [id, callback] : cancelled) { (void)id; if (callback) callback("WALLPAPER_CANCELLED", {}); }
        CancelSelected(); recordsPending = 0;
        transaction.Cancel();
        devicePending = false;
        nextDeviceCheck = 0; deviceFailures = 0;
        deviceNetworkFailed = false; deviceError = Error::None;
        if (!worker) return;
        std::lock_guard lock(worker->mutex);
        if (worker->running) worker->running->Cancel(forgetCredentials);
        if (worker->imageRead) worker->imageRead->Cancel(false);
        for (auto& task : worker->tasks) task.cancel->Cancel(forgetCredentials);
        worker->tasks.clear(); worker->results.clear();
    }
    void Enqueue(Task task) {
        if (closed || disabled) return;
        if (!worker) {
            worker = std::make_shared<Worker>();
            worker->transport = options.transport; worker->credentials = options.credentials;
            worker->clock = options.clock; worker->window = window;
            thread = std::thread(Run, worker);
        }
        // Generation identifies an account lifetime, not an individual job.
        const bool device = task.operation == Operation::Device;
        const bool background = device || WallpaperOperation(task.operation) || MembershipOperation(task.operation);
        task.generation = generation;
        if (!task.cancel) task.cancel = std::make_shared<Cancellation>();
        {
            std::lock_guard lock(worker->mutex);
            auto position = worker->tasks.end();
            const bool checkout = task.operation == Operation::MembershipCheckout;
            if (checkout || task.operation == Operation::WallpaperAuthorize || task.operation == Operation::WallpaperLike) {
                // Only an avatar fetch is safe to interrupt. Even a running
                // stats read may be rotating credentials on this worker.
                if (worker->loadingAvatar && worker->running && !worker->running->Cancelled()) {
                    worker->running->Cancel(false);
                    Task image;
                    image.operation = Operation::LoadAvatar;
                    image.generation = generation;
                    image.cancel = std::make_shared<Cancellation>();
                    worker->tasks.push_back(std::move(image));
                    position = worker->tasks.end();
                }
                while (position != worker->tasks.begin()) {
                    const auto op = (position - 1)->operation;
                    // Keep grants and ticket claims in order relative to one another.
                    if (op != Operation::WallpaperStats && op != Operation::LoadAvatar &&
                        !(checkout && op == Operation::WallpaperDownload)) break;
                    --position;
                }
            }
            worker->tasks.insert(position, std::move(task));
        }
        if (device) devicePending = true;
        else if (!background) busy = true;
        worker->cv.notify_one();
        if (!background) Publish();
    }
    void StartRestore() {
        restoreRetryAt = 0;
        error = Error::None;
        status = "restoring";
        Task task; task.operation = Operation::Restore; Enqueue(std::move(task));
    }
    void ScheduleDeviceCheck(Error result, bool first = false) {
        const bool quietRetry = result == Error::Network && !deviceNetworkFailed;
        deviceNetworkFailed = result == Error::Network;
        if (quietRetry) {
            // One 10-15s retry for a dropped connection. Keep any prior
            // warning until a successful check actually clears it.
            nextDeviceCheck = options.clock() + 15 - pollSplay;
            return;
        }
        deviceError = result;
        if (Retryable(result)) {
            deviceFailures = std::min(deviceFailures + 1, 3u);
            nextDeviceCheck = options.clock() + std::min(300u, 60u << deviceFailures);
        } else {
            deviceFailures = 0;
            nextDeviceCheck = options.clock() + 60 - (first ? pollSplay : 0);
        }
    }
    void Drain() {
        if (closed || !worker) return;
        std::deque<Result> results;
        {
            std::lock_guard lock(worker->mutex); results.swap(worker->results);
        }
        for (auto& result : results) {
            if (closed || result.generation != generation) continue;
            if (result.operation == Operation::RestoreHint) {
                if (status == "restoring" && !profile &&
                    (restoringName != result.id || restoringAvatar != result.avatarHint)) {
                    restoringName = std::move(result.id);
                    restoringAvatar = std::move(result.avatarHint);
                    Publish();
                }
                continue;
            }
            if (result.operation == Operation::LoadAvatar) {
                if (SignedIn() && result.profile && profile->id == result.profile->id &&
                    profile->avatarUrl != result.profile->avatarUrl) {
                    profile->avatarUrl = std::move(result.profile->avatarUrl);
                    Publish();
                }
                continue;
            }
            if (MembershipOperation(result.operation)) { CompleteMembership(result); continue; }
            if (result.operation == Operation::WallpaperAuthorize) {
                const auto found = downloadAuthorizations.find(result.request);
                auto callback = found == downloadAuthorizations.end() ? WallpaperDelivery{} : std::move(found->second);
                if (found != downloadAuthorizations.end()) downloadAuthorizations.erase(found);
                const auto failure = result.error == Error::None ? std::string{} :
                    result.error == Error::WallpaperQuota ? "WALLPAPER_DOWNLOAD_QUOTA" :
                    result.error == Error::Cancelled ? "WALLPAPER_CANCELLED" : "WALLPAPER_DOWNLOAD_AUTHORIZATION";
                if (profile && !result.profile) {
                    CancelWork(); busy = false; profile.reset(); status = "signed-out"; error = result.error; Publish();
                }
                if (callback) callback(failure, failure.empty() ? std::move(result.deliveryUrl) : std::string{});
                continue;
            }
            if (WallpaperOperation(result.operation)) {
                if (result.operation == Operation::WallpaperDownload && recordsPending) --recordsPending;
                const auto recordingError = result.error == Error::WallpaperQuota ?
                    "WALLPAPER_DOWNLOAD_STATS_QUOTA" : "WALLPAPER_DOWNLOAD_STATS_FAILED";
                if (result.operation == Operation::WallpaperDownload && result.error != Error::None)
                    PublishRecordingNotice(result.id, recordingError);
                if (profile && !result.profile) {
                    CancelWork(); busy = false; profile.reset(); status = "signed-out";
                    error = result.error; Publish(); continue;
                }
                if (result.operation == Operation::WallpaperDownload) {
                    if (result.id == engagementId && !engagementBusy) {
                        if (result.error == Error::None) StartStats();
                        else {
                            engagement.reset(); engagementStatus = "failed";
                            engagementError = recordingError; PublishEngagement();
                        }
                    }
                    continue;
                }
                if (result.selection != selectionGeneration || result.id != engagementId) continue;
                engagementBusy = engagementWriting = false;
                engagement = std::move(result.engagement);
                engagementStatus = result.error == Error::None && engagement ? "ready" : "failed";
                engagementError = result.error == Error::None ? "" : result.error == Error::AuthRequired ?
                    "WALLPAPER_AUTH_REQUIRED" : result.operation == Operation::WallpaperLike ?
                    "WALLPAPER_LIKE_FAILED" : "WALLPAPER_STATS_UNAVAILABLE";
                PublishEngagement(); continue;
            }
            if (result.operation == Operation::Device) {
                devicePending = false;
                if (!result.profile) {
                    // Device invalidation also invalidates any queued user operation.
                    CancelWork(); busy = false; profile.reset(); status = "signed-out";
                    error = result.error; Publish();
                } else {
                    const auto previousError = VisibleError();
                    ScheduleDeviceCheck(result.error);
                    if (!busy) {
                        const bool changed = previousError != VisibleError() || !profile || !SameProfile(*profile, *result.profile);
                        profile = std::move(result.profile); status = "signed-in";
                        if (changed) Publish();
                    }
                }
                // A queued user job owns busy and the next public completion.
                continue;
            }
            if (result.operation == Operation::Restore && !result.profile && transaction.active) {
                // A background restore retry finished after the user started signing
                // in: the browser sign-in is still the one that counts. Reporting
                // signed-out here would invite a second login that voids the first.
                restoreRetryAt=0;restoreFailures=0;
                continue;
            }
            const bool hadProfile = profile.has_value();
            busy = false; error = result.error; profile = std::move(result.profile);
            if (hadProfile && !profile) {
                // A foreground refresh or profile edit can also discover a
                // revoked device. Retire its QR, poll and every queued result
                // before allowing another account to sign in.
                status = "signed-out";
                CancelWork();
                Publish();
                continue;
            }
            if (result.operation == Operation::Restore && !profile && Retryable(error)) {
                restoreFailures = std::min(restoreFailures + 1, 7u);
                // Networking may still be coming up when Windows starts Lume.
                // Allow one quiet reconnect, without claiming an offline login.
                if (restoreFailures == 1 && error == Error::Network) {
                    error = Error::None;
                    restoreRetryAt = options.clock() + 1 + pollSplay % 2;
                } else {
                    restoreRetryAt = options.clock() + std::min(300LL,
                        (5LL << (restoreFailures - 1)) + pollSplay);
                }
                status = "restoring";
            } else {
                restoreRetryAt = 0; restoreFailures = 0;
                restoringName.clear();
                std::string{}.swap(restoringAvatar);
                if (result.operation == Operation::Logout) profile.reset();
                status = profile ? "signed-in" : "signed-out";
                // UpdateName and UploadAvatar both verify the device before
                // saving. A prior probe warning must not fail a successful edit.
                if (profile && error == Error::None &&
                    (result.operation == Operation::Login || result.operation == Operation::Restore ||
                     result.operation == Operation::Refresh || result.operation == Operation::Name ||
                     result.operation == Operation::Avatar)) ScheduleDeviceCheck(error, !hadProfile);
            }
            Publish();
        }
    }
    void Tick() {
        Drain();
        if (closed) return;
        if (transaction.active && options.clock() >= transaction.expires) {
            CancelWork(); busy = false; status = "signed-out"; profile.reset(); error = Error::CallbackExpired; Publish();
        } else if (restoreRetryAt && !busy && !profile && !transaction.active && options.clock() >= restoreRetryAt) {
            StartRestore();
        } else if (profile && !busy && !devicePending && nextDeviceCheck && options.clock() >= nextDeviceCheck) {
            Task task; task.operation = Operation::Device; Enqueue(std::move(task));
        }
        if (nextMembershipCheck && options.clock() >= nextMembershipCheck) CheckMembership();
        // A successful device check can reuse the same profile indefinitely.
        // Publish the expiry once, without changing the worker's verified data.
        if (publishedVip && !ActiveVip()) Publish();
    }
    bool Restore() {
        if (closed || !OnUiThread()) return false;
        if (restored) return true;
        restored = true;
        if (disabled) return true;
        if (busy || transaction.active || profile) return true;
        error = Error::None; StartRestore(); return true;
    }
    void Logout(Error completion = Error::LocalLogout) {
        CancelWork(); profile.reset(); status = "signed-out"; busy = false;
        error = completion;
        if (!disabled) {
            // Local erase is immediate. Queued erase also follows any racing cancelled save.
            try { options.credentials->Clear(); } catch (...) { error = Error::Storage; }
            Task task; task.operation = Operation::Logout; task.completionError = completion; Enqueue(std::move(task));
        } else Publish();
    }
    std::wstring HandlePage(const ui::AccountPageCommand& command, HWND owner) {
        if (closed || !OnUiThread()) return State();
        if (command.action != ui::AccountAction::UpdateName && command.action != ui::AccountAction::MembershipCheckout &&
            !command.value.empty()) {
            error = Error::InvalidCommand; Publish(); return State();
        }
        try {
            switch (command.action) {
            case ui::AccountAction::Snapshot: Publish(); break;
            case ui::AccountAction::MembershipSnapshot: PublishMembership(); return MembershipState();
            case ui::AccountAction::MembershipRetry:
                if (membershipError != Error::None) CheckMembership();
                return MembershipState();
            case ui::AccountAction::MembershipCancelSwitch:
                // Only a switch deferred behind a status poll is reversible.
                // StartCheckout already owns the request once it is dispatched.
                if (!queuedPlan.empty()) {
                    queuedPlan.clear();
                    PublishMembership();
                }
                return MembershipState();
            case ui::AccountAction::MembershipCheckout:
                if (!SignedIn() || busy || disabled || !queuedPlan.empty() || membershipStatus == "verifying" ||
                    membershipStatus == "creating" || (membershipStatus == "pending" && command.value == membershipPlan) ||
                    (membershipStatus == "paid" && membershipError != Error::None) ||
                    !MembershipAmountFen(command.value)) {
                    PublishMembership(); return MembershipState();
                }
                if (membershipTaskPending) {
                    if (TrackingOrder()) queuedPlan = command.value;
                    PublishMembership();
                } else StartCheckout(command.value);
                return MembershipState();
            case ui::AccountAction::RetryRestore:
                if (restoreRetryAt && status == "restoring" && !busy) StartRestore();
                else Publish();
                break;
            case ui::AccountAction::Logout: Logout(); break;
            case ui::AccountAction::CancelLogin:
                if (status == "authorizing") Logout(Error::Cancelled);
                break;
            case ui::AccountAction::Login:
                if (busy || profile || status == "restoring") break;
                restoreRetryAt=0;restoreFailures=0;
                if (disabled || !options.openBrowser) throw Failure(Error::Browser);
                {
                    std::uint16_t port = 0;
                    if (options.startLoginLoopback) {
                        try { port = options.startLoginLoopback(); }
                        catch (...) { throw Failure(Error::ProtocolRegistration); }
                        if (!port) throw Failure(Error::ProtocolRegistration);
                    } else {
                        bool registered = options.verification;
                        try { if (options.ensureLoginProtocol) registered = options.ensureLoginProtocol(); }
                        catch (...) { registered = false; }
                        if (!registered) throw Failure(Error::ProtocolRegistration);
                    }
                    auto url = transaction.Begin(options.clock(), port);
                    status = "authorizing"; busy = true; error = Error::None; profile.reset();
                    if (!ValidAuthorizationUrl(url) || !options.openBrowser(Wide(url))) {
                        transaction.Cancel(); status = "signed-out"; busy = false; throw Failure(Error::Browser);
                    }
                    Publish();
                }
                break;
            case ui::AccountAction::Refresh:
            case ui::AccountAction::UpdateName:
                if (busy) break;
                if (!profile) throw Failure(Error::AuthRequired);
                {
                    Task task; task.operation = command.action == ui::AccountAction::Refresh ? Operation::Refresh : Operation::Name;
                    if (task.operation == Operation::Name) task.value = NormalizeName(command.value);
                    error = Error::None; Enqueue(std::move(task));
                }
                break;
            case ui::AccountAction::ChooseAvatar:
                if (busy) break;
                if (!profile) throw Failure(Error::AuthRequired);
                if (!options.chooseAvatarFile) throw Failure(Error::InvalidAvatar);
                {
                    const auto current = generation;
                    busy = true; error = Error::None; Publish();
                    std::optional<std::wstring> path;
                    try { path = options.chooseAvatarFile(owner); }
                    catch (...) { if (!closed && current == generation) busy = false; throw; }
                    if (closed || current != generation) break;
                    busy = false;
                    if (path) { Task task; task.operation = Operation::Avatar; task.path = *path; Enqueue(std::move(task)); }
                    else Publish();
                }
                break;
            default: throw Failure(Error::InvalidCommand);
            }
        } catch (const Failure& failure) { error = failure.code; if (!worker && !transaction.active) busy = false; Publish(); }
        catch (...) { error = Error::Service; Publish(); }
        return State();
    }
    bool HandleCallback(std::wstring_view uri) {
        if (closed || !OnUiThread() || disabled) return false;
        try {
            Task task; task.operation = Operation::Login;
            if (uri.size() > 8192) throw Failure(Error::CallbackInvalid);
            task.grant = transaction.Complete(Utf8(uri), options.clock());
            error = Error::None; Enqueue(std::move(task)); return true;
        } catch (const Failure& failure) {
            error = failure.code;
            if (status == "authorizing" && !transaction.active && !busy) status = "signed-out";
            if (failure.code == Error::CallbackExpired || failure.code == Error::AuthorizationDenied) {
                status = "signed-out"; busy = false;
            }
            Publish(); return false;
        } catch (...) { error = Error::CallbackInvalid; Publish(); return false; }
    }
    void Shutdown() {
        if (closed) return;
        closed = true; CancelWork(false); notify = {};
        if (worker) {
            {
                std::lock_guard lock(worker->mutex); worker->stop = true; worker->window = nullptr; worker->results.clear();
            }
            worker->cv.notify_all();
        }
        if (window) { KillTimer(window, TickTimer); DestroyWindow(window); window = nullptr; }
        if (thread.joinable()) {
            std::unique_lock lock(worker->mutex);
            // The native HTTP port has a 15s deadline. Allow an already-consumed
            // refresh response to commit before the production process exits.
            // Injected verification ports keep their original bounded shutdown.
            const auto done = worker->finished.wait_for(lock, std::chrono::milliseconds(options.verification ? 200 : 16000),
                [&] { return worker->done; });
            lock.unlock();
            if (done) thread.join();
            else thread.detach(); // Only shared ports/state remain, never an Impl or UI pointer.
        }
        profile.reset(); busy = false; status = "signed-out"; ++revision;
    }
    AccountSessionOptions options;
    Notify notify;
    DWORD uiThread = 0;
    HWND window = nullptr;
    bool closed = false, disabled = false, restored = false, busy = false, devicePending = false;
    std::uint64_t generation = 0, revision = 0;
    bool publishedVip = false;
    std::uint64_t membershipRevision = 0;
    bool membershipTaskPending = false;
    std::int64_t nextMembershipCheck = 0;
    unsigned membershipFailures = 0;
    MembershipOrder membership;
    std::string membershipStatus = "idle", membershipPlan, queuedPlan;
    Error membershipError = Error::None;
    std::uint64_t selectionGeneration = 0, engagementRevision = 0;
    std::uint64_t engagementAccountGeneration = 0;
    unsigned recordsPending = 0;
    bool engagementBusy = false, engagementWriting = false;
    std::string engagementId, engagementAccount, engagementStatus = "idle", engagementError;
    std::optional<WallpaperEngagement> engagement;
    std::shared_ptr<Cancellation> selectedCancellation;
    unsigned pollSplay = 0, deviceFailures = 0;
    bool deviceNetworkFailed = false;
    Error deviceError = Error::None;
    std::int64_t nextDeviceCheck = 0;
    std::int64_t restoreRetryAt = 0;
    unsigned restoreFailures = 0;
    std::string restoringName, restoringAvatar;
    std::string status = "signed-out";
    Error error = Error::None;
    std::optional<Profile> profile;
    Transaction transaction;
    std::shared_ptr<Worker> worker;
    std::thread thread;
    std::uint64_t nextDownloadAuthorization = 0;
    std::map<std::uint64_t, WallpaperDelivery> downloadAuthorizations;
};
AccountSession::AccountSession(HINSTANCE instance, AccountSessionOptions options, Notify notify)
    : impl_(std::make_unique<Impl>(instance, std::move(options), std::move(notify))) {}
AccountSession::~AccountSession() = default;
bool AccountSession::Restore() { return impl_->Restore(); }
void AccountSession::DrainReady() {
    if (impl_->closed || !impl_->OnUiThread()) return;
    try { impl_->Drain(); }
    catch (...) { if (!impl_->closed) { impl_->error = Error::Service; impl_->Publish(); } }
}
std::wstring AccountSession::HandlePage(const ui::AccountPageCommand& command, HWND owner) { return impl_->HandlePage(command, owner); }
bool AccountSession::HandleCallback(std::wstring_view uri) { return impl_->HandleCallback(uri); }
std::wstring AccountSession::State() const { return impl_->State(); }
std::wstring AccountSession::MembershipState() const { return impl_->MembershipState(); }
bool AccountSession::SignedIn() const { return impl_->SignedIn(); }
std::wstring AccountSession::RestoringDisplayName() const {
    return !impl_->closed && impl_->status == "restoring" ? Wide(impl_->restoringName) : std::wstring{};
}
const std::string& AccountSession::RestoringAvatar() const {
    static const std::string empty;
    return !impl_->closed && impl_->status == "restoring" ? impl_->restoringAvatar : empty;
}
void AccountSession::HandleWallpaper(const ui::WallpaperPageCommand& command) { impl_->HandleWallpaper(command); }
bool AccountSession::SetWallpaperLike(std::string id, bool liked) { return impl_->SetWallpaperLike(std::move(id), liked); }
void AccountSession::RecordWallpaperDownload(std::string id, std::string source) {
    impl_->RecordWallpaperDownload(std::move(id), std::move(source));
}
void AccountSession::AuthorizeWallpaperDownload(std::string id, std::string source, std::function<void(std::string)> completed) {
    if (!completed) return;
    impl_->Authorize(std::move(id), std::move(source), false,
        [done = std::move(completed)](std::string error, std::string) { done(std::move(error)); });
}
void AccountSession::AuthorizeWallpaperDelivery(std::string id, std::string source, WallpaperDelivery completed) {
    impl_->Authorize(std::move(id), std::move(source), true, std::move(completed));
}
std::wstring AccountSession::WallpaperState() const { return impl_->WallpaperState(); }
void AccountSession::Shutdown() { impl_->Shutdown(); }
bool AccountSession::HasWork() const {
    return !impl_->closed && (impl_->busy || impl_->devicePending || impl_->engagementBusy || impl_->recordsPending || !impl_->downloadAuthorizations.empty() ||
        impl_->transaction.active || impl_->profile.has_value() ||
        impl_->restoreRetryAt || impl_->status == "restoring" || impl_->status == "authorizing");
}
}
