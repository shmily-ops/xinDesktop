#pragma once
#include "apps/settings-shell/remake_daily_notice.h"
#include "apps/settings-shell/settings_text.h"
#include "core/application_settings/application_settings.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace lume::remake {
// The settings window owns this object and calls its methods on the UI thread.
class RemakeUpdates final {
public:
    RemakeUpdates() = default;
    ~RemakeUpdates() { Shutdown(); }
    RemakeUpdates(const RemakeUpdates&) = delete;
    RemakeUpdates& operator=(const RemakeUpdates&) = delete;

    void Initialize(HWND window, UINT resultMessage,
        std::shared_ptr<application_settings::IUpdateTransport> transport = {},
        std::shared_ptr<application_settings::IUpdateInstaller> installer = {},
        std::string currentVersion = application_settings::CurrentVersion,
        std::wstring installDirectory = {}, bool defaultNotify = true);
    static constexpr UINT_PTR NoticeTimer = 0x7466;
    static constexpr UINT_PTR InstallTimer = 0x7467;
    void SetNoticeSchedule(bool islandEnabled);
    void OnNoticeTimer();
    void OnInstallTimer();
    void PresentNotice(const std::string& ledgerPath, const std::function<bool(const std::string&)>& show);
    bool DailyNoticePending() const;
    bool TakeDailyNotice();
    void Check();
    void Download();
    void CancelDownload();
    void Install();
    // Only completion of a manifest check may cause an island notice.
    bool Finish();
    void Shutdown();
    void Toggle(bool automaticSetting);
    bool Available() const { return release_.update.status == "available"; }
    bool ShowReminder() const { return Available(); }
    bool Downloading() const { return transfer_ == Transfer::Downloading || Cancelling(); }
    bool Cancelling() const { return transfer_ == Transfer::Cancelling; }
    bool Ready() const { return transfer_ == Transfer::Ready; }
    bool Installing() const { return transfer_ == Transfer::Installing; }
    bool Failed() const { return failed_; }
    int Progress() const { return progress_; }
    std::uint64_t SizeBytes() const { return release_.installer.size; }

    bool checking = false, notify = true, automatic = false;
    std::wstring installed, latest;
    labels::Text latestLabel = labels::NotChecked, status = labels::Empty;

private:
    enum class Transfer { Idle, Downloading, Cancelling, Ready, Installing };
    struct Request;
    template<class Work> bool Start(Work work);
    void BeginCheck(bool background);
    void FinishCheck(application_settings::ManifestResult release);
    void ResetTransfer(labels::Text message, bool failed);
    void ScheduleAfter(UINT delay);
    ULONGLONG nextCheck_ = 0;
    bool scheduled_ = false;
    bool backgroundCheck_ = false;
    DailyUpdateNotice daily_;
    bool isolated_ = false;
    bool failed_ = false;
    Transfer transfer_ = Transfer::Idle;
    int progress_ = 0;
    std::string currentVersion_;
    std::wstring installDirectory_;
    application_settings::ManifestResult release_;
    application_settings::PreparedUpdate prepared_;
    std::shared_ptr<application_settings::IUpdateTransport> transport_;
    std::shared_ptr<application_settings::IUpdateInstaller> installer_;
    std::shared_ptr<Request> request_;
    HWND window_ = nullptr;
    UINT resultMessage_ = 0;
};
}
