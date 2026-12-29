#include "apps/settings-shell/remake_updates.h"
#include "platform/windows/application_settings/application_settings_ports.h"
#include "core/update_notification/update_notification.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

namespace lume::remake {
namespace {
constexpr wchar_t SettingsKey[] = L"Software\\LumeRemake\\Updates";
constexpr wchar_t NotifyValue[] = L"Notify";
constexpr wchar_t AutomaticValue[] = L"Automatic";
constexpr wchar_t OpenDayValue[] = L"LastSettingsOpenDay";
constexpr UINT InstallTimeout = 60 * 1000;
constexpr UINT MaxFirstDelay = 90000;

int LocalDay() {
    SYSTEMTIME local{};
    GetLocalTime(&local);
    return local.wYear * 10000 + local.wMonth * 100 + local.wDay;
}

bool ClaimOpenDay(int day) {
    DWORD previous = 0, size = sizeof(previous);
    const DWORD today = static_cast<DWORD>(day);
    const auto result = RegGetValueW(HKEY_CURRENT_USER, SettingsKey, OpenDayValue,
        RRF_RT_REG_DWORD, nullptr, &previous, &size);
    if (result == ERROR_SUCCESS) {
        if (previous >= today) return false;
    } else if (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND) return false;
    return RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, OpenDayValue,
        REG_DWORD, &today, sizeof(today)) == ERROR_SUCCESS;
}

// Background update reads share the public gateway with sign-in. Spread
// startup bursts and periodic checks even after a coordinated PC restart.
UINT NoticeDelay(bool first) {
    LARGE_INTEGER ticks{};
    QueryPerformanceCounter(&ticks);
    std::minstd_rand random(ticks.LowPart ^ GetCurrentProcessId());
    return first ? std::uniform_int_distribution<UINT>(30000, MaxFirstDelay)(random)
                 : std::uniform_int_distribution<UINT>(55 * 60000, 65 * 60000)(random);
}

bool ReadSwitch(const wchar_t* name, bool fallback) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey, name, RRF_RT_REG_DWORD,
            nullptr, &value, &size) != ERROR_SUCCESS || value > 1) return fallback;
    return value != 0;
}
}

struct RemakeUpdates::Request {
    Request(HWND target, UINT resultMessage) : window(target), message(resultMessage) {}

    // At most one unread progress/completion event. A cancelled download still
    // needs the completion event; only Shutdown disconnects the window.
    void PostLocked() {
        if (window && !posted) posted = PostMessageW(window, message, 0, 0) != FALSE;
    }
    void Progress(int value) {
        std::lock_guard lock(mutex);
        value = std::clamp(value, 0, 99); // Reserve 100% for a verified file.
        if (cancellation.cancelled || value <= progress) return;
        progress = value;
        PostLocked();
    }

    HWND window;
    UINT message;
    application_settings::Cancellation cancellation;
    std::mutex mutex;
    bool posted = false, complete = false, failed = false;
    int progress = 0;
    application_settings::ManifestResult release;
    application_settings::PreparedUpdate prepared;
    std::string launchError;
};

template<class Work>
bool RemakeUpdates::Start(Work work) {
    try {
        auto job = std::make_shared<Request>(window_, resultMessage_);
        // No references to the shell on the worker. The lock orders shutdown
        // against the final post without waiting on networking or the installer.
        std::thread([job, work = std::move(work)] {
            try {
                if (!job->cancellation.cancelled) work(*job);
            } catch (...) { job->failed = true; }
            std::lock_guard lock(job->mutex);
            job->complete = true;
            job->PostLocked();
        }).detach();
        request_ = std::move(job);
        return true;
    } catch (...) { return false; }
}

void RemakeUpdates::Initialize(HWND window, UINT resultMessage,
    std::shared_ptr<application_settings::IUpdateTransport> transport,
    std::shared_ptr<application_settings::IUpdateInstaller> installer,
    std::string currentVersion, std::wstring installDirectory, bool defaultNotify) {
    Shutdown();
    window_ = window;
    resultMessage_ = resultMessage;
    currentVersion_ = std::move(currentVersion);
    installed.assign(currentVersion_.begin(), currentVersion_.end());
    isolated_ = transport || installer;
    transport_ = isolated_ ? std::move(transport) : platform::windows::CreateApplicationUpdateTransport(false);
    installer_ = isolated_ ? std::move(installer) : platform::windows::CreateApplicationUpdateInstaller(false);
    installDirectory_ = installDirectory.empty() ?
        std::filesystem::path(platform::windows::ApplicationSettingsExecutablePath()).parent_path().wstring() :
        std::move(installDirectory);
    latest.clear();
    latestLabel = labels::NotChecked;
    notify = isolated_ ? defaultNotify : ReadSwitch(NotifyValue, defaultNotify);
    automatic = !isolated_ && ReadSwitch(AutomaticValue, false);
}

void RemakeUpdates::ScheduleAfter(UINT delay) {
    scheduled_ = SetTimer(window_, NoticeTimer, delay, nullptr) != 0;
}

void RemakeUpdates::SetNoticeSchedule(bool islandEnabled) {
    if (!window_) return;
    const bool visible = IsWindowVisible(window_) && !IsIconic(window_);
    using Opening = DailyUpdateNotice::Opening;
    auto opening = Opening::Silent;
    if (visible && notify && transfer_ == Transfer::Idle && (!checking || backgroundCheck_)) {
        // Reuse the startup check (including one already in flight). Never
        // leave a popup armed until an unrelated hourly refresh.
        if (!checking && Available()) opening = Opening::Available;
        else opening = Opening::AwaitCheck;
    }
    daily_.Visibility(visible, LocalDay(), opening, [this](int day) { return isolated_ || ClaimOpenDay(day); });
    if (!notify || (!islandEnabled && !visible)) {
        if (scheduled_) KillTimer(window_, NoticeTimer);
        scheduled_ = false;
        return;
    }
    const auto now = GetTickCount64();
    // Bring the existing deadline forward only for the first interactive
    // opening. Quiet starts retain their 30–90 s jitter. Subsequent size
    // messages and the island share this timer and its in-flight request.
    if (daily_.AwaitingCheck() && !checking && (!nextCheck_ || nextCheck_ > now + 3000)) {
        nextCheck_ = now + NoticeDelay(true) / 30;
        ScheduleAfter(static_cast<UINT>(nextCheck_ - now));
        return;
    }
    if (scheduled_) return;
    if (!nextCheck_) nextCheck_ = now + NoticeDelay(true);
    ScheduleAfter(nextCheck_ > now ? static_cast<UINT>(nextCheck_ - now) : 1u);
}

void RemakeUpdates::OnNoticeTimer() {
    if (!scheduled_ || !notify) return;
    const auto now = GetTickCount64();
    if (nextCheck_ > now) {
        ScheduleAfter(static_cast<UINT>(nextCheck_ - now));
        return;
    }
    if (checking || transfer_ != Transfer::Idle) {
        ScheduleAfter(60000);
        return;
    }
    BeginCheck(true);
}

void RemakeUpdates::PresentNotice(const std::string& ledgerPath, const std::function<bool(const std::string&)>& show) {
    if (!scheduled_ || !notify || !Available() || checking || transfer_ != Transfer::Idle || ledgerPath.empty()) return;
    // Apply the original six-hour delivery limit only to eligible remake releases.
    auto file = platform::windows::CreateApplicationSettingsFile(ledgerPath);
    if (!file) return;
    update_notification::Policy policy(*file, currentVersion_);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    policy.Complete(false, release_, {std::chrono::duration_cast<std::chrono::milliseconds>(now).count(), LocalDay()},
        [&](const update_notification::Notice& notice) { return show(notice.version); });
}

bool RemakeUpdates::DailyNoticePending() const {
    return notify && Available() && !checking && transfer_ == Transfer::Idle && daily_.Pending(LocalDay());
}

bool RemakeUpdates::TakeDailyNotice() {
    return window_ && IsWindowVisible(window_) && !IsIconic(window_) &&
        DailyNoticePending() && daily_.Take(LocalDay());
}

void RemakeUpdates::Check() {
    daily_.Cancel();
    BeginCheck(false);
}

void RemakeUpdates::BeginCheck(bool background) {
    // A periodic refresh must never replace a download or its verified descriptor.
    if (!window_ || checking || transfer_ != Transfer::Idle) return;
    // Manual checks stay immediate and also satisfy the background schedule.
    const UINT delay = NoticeDelay(false);
    nextCheck_ = GetTickCount64() + delay;
    if (scheduled_) ScheduleAfter(delay);
    checking = true;
    backgroundCheck_ = background;
    failed_ = false;
    if (!Available()) latest.clear();
    latestLabel = labels::Checking;
    status = labels::CheckingStatus;
    if (!transport_ || !Start([transport = transport_, current = currentVersion_](Request& job) {
        const auto response = transport->Fetch(job.cancellation);
        if (response.error.empty() && !job.cancellation.cancelled)
            job.release = application_settings::EvaluateRemakeManifest(response.body, current);
    })) FinishCheck({});
}

void RemakeUpdates::FinishCheck(application_settings::ManifestResult release) {
    checking = false;
    backgroundCheck_ = false;
    latest.clear();
    release_ = {};
    if (release.update.status == "incompatible") {
        status = latestLabel = labels::NoUpdates;
    } else if (!release.error.empty() ||
               (release.update.status != "available" && release.update.status != "current")) {
        latestLabel = labels::Unavailable;
        status = labels::UpdateCheckFailed;
    } else {
        release_ = std::move(release);
        latest.assign(release_.update.version.begin(), release_.update.version.end());
        latestLabel = labels::Empty;
        status = Available() ? labels::UpdateAvailable : labels::CurrentVersion;
    }
    daily_.Checked(LocalDay(), notify && Available());
}

void RemakeUpdates::ResetTransfer(labels::Text message, bool failed) {
    prepared_ = {};
    progress_ = 0;
    transfer_ = Transfer::Idle;
    failed_ = failed;
    status = message;
}

void RemakeUpdates::Download() {
    if (!window_ || checking || !Available() || transfer_ != Transfer::Idle) return;
    daily_.Cancel();
    transfer_ = Transfer::Downloading;
    failed_ = false;
    status = labels::UpdateDownloading;
    if (!installer_ || !Start([installer = installer_, release = release_](Request& job) {
        job.prepared = installer->Download(release, job.cancellation,
            [&job](int percent) { job.Progress(percent); });
    })) ResetTransfer(labels::UpdateDownloadFailed, true);
}

void RemakeUpdates::CancelDownload() {
    if (transfer_ != Transfer::Downloading || !request_) return;
    transfer_ = Transfer::Cancelling;
    status = labels::UpdateCancelling;
    request_->cancellation.cancelled = true;
}

void RemakeUpdates::Install() {
    if (!window_ || !Ready()) return;
    transfer_ = Transfer::Installing;
    failed_ = false;
    status = labels::UpdateInstalling;
    // Use the same installer and descriptor that verified this download.
    if (installDirectory_.empty() || !Start([installer = installer_, release = release_,
            file = prepared_, directory = installDirectory_](Request& job) {
        job.launchError = installer->Launch(file, release, directory);
    })) {
        transfer_ = Transfer::Ready;
        failed_ = true;
        status = labels::UpdateInstallFailed;
    }
}

bool RemakeUpdates::Finish() {
    const auto job = request_;
    if (!job) return false;
    {
        std::lock_guard lock(job->mutex);
        job->posted = false;
        if (Downloading()) progress_ = job->progress;
        if (!job->complete) return false;
    }
    request_.reset();
    if (checking) {
        FinishCheck(std::move(job->release));
        return true;
    }
    if (Cancelling() || job->prepared.error == "update-cancelled") {
        ResetTransfer(labels::UpdateCancelled, false);
    } else if (job->prepared.error == "update-checksum" || job->launchError == "update-checksum") {
        ResetTransfer(labels::UpdateChecksumFailed, true);
    } else if (Downloading()) {
        if (job->failed || !job->prepared.error.empty() || job->prepared.path.empty()) {
            ResetTransfer(labels::UpdateDownloadFailed, true);
        } else {
            prepared_ = std::move(job->prepared);
            progress_ = 100;
            transfer_ = Transfer::Ready;
            status = labels::UpdateReady;
        }
    } else if (Installing()) {
        if (job->failed || !job->launchError.empty()) {
            transfer_ = Transfer::Ready;
            failed_ = true;
            status = labels::UpdateInstallFailed;
        } else {
            // Setup owns the verified file now. It requests a normal shutdown;
            // if it exits before doing so the user can start another download.
            prepared_ = {};
            if (!SetTimer(window_, InstallTimer, InstallTimeout, nullptr)) OnInstallTimer();
        }
    }
    return false;
}

void RemakeUpdates::OnInstallTimer() {
    if (!window_ || !Installing() || request_) return;
    KillTimer(window_, InstallTimer);
    ResetTransfer(labels::UpdateInstallTimeout, true);
}

void RemakeUpdates::Shutdown() {
    if (scheduled_) KillTimer(window_, NoticeTimer);
    if (window_ && Installing()) KillTimer(window_, InstallTimer);
    scheduled_ = false;
    backgroundCheck_ = false;
    daily_ = {};
    nextCheck_ = 0;
    if (auto job = std::move(request_)) {
        std::lock_guard lock(job->mutex);
        job->window = nullptr;
        job->cancellation.cancelled = true;
    }
    transport_.reset();
    installer_.reset();
    release_ = {};
    ResetTransfer(labels::Empty, false);
    checking = false;
    window_ = nullptr;
}

void RemakeUpdates::Toggle(bool automaticSetting) {
    bool& setting = automaticSetting ? automatic : notify;
    const DWORD value = setting ? 0u : 1u;
    if (!isolated_ && RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, automaticSetting ? AutomaticValue : NotifyValue,
            REG_DWORD, &value, sizeof(value)) != ERROR_SUCCESS) {
        status = labels::UpdateSaveFailed;
        return;
    }
    setting = value != 0;
    if (!notify) daily_.Cancel();
}
}
