#pragma once
#include "core/account/ports.h"
#include "core/ui/account_page_protocol.h"
#include "core/ui/wallpaper_page_protocol.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace lume::shell {
struct AccountSessionOptions {
    std::string storageDirectory;
    bool verification = false;
    // Shared ports outlive cancelled work; verification never creates production ports.
    std::shared_ptr<account::ITransport> transport;
    std::shared_ptr<account::ICredentials> credentials;
    account::Clock clock;
    std::function<bool(std::wstring_view)> openBrowser;
    std::function<std::optional<std::wstring>(HWND)> chooseAvatarFile;
    std::function<bool()> ensureLoginProtocol;
    // A separate desktop edition owns its listener. Failure must never claim the shared URI scheme.
    std::function<std::uint16_t()> startLoginLoopback;
};
class AccountSession final {
public:
    using Notify = std::function<void(const std::wstring&)>;
    AccountSession(HINSTANCE, AccountSessionOptions, Notify);
    ~AccountSession();
    AccountSession(const AccountSession&) = delete;
    AccountSession& operator=(const AccountSession&) = delete;
    // All public calls and destruction belong to the creating UI thread.
    bool Restore();
    // Consume already completed jobs before first paint, without pumping other windows.
    void DrainReady();
    std::wstring HandlePage(const ui::AccountPageCommand&, HWND owner = nullptr);
    bool HandleCallback(std::wstring_view);
    std::wstring State() const;
    std::wstring MembershipState() const;
    bool SignedIn() const;
    // Native display only. The public account-state profile stays null
    // until verification, including when a cached name is available.
    std::wstring RestoringDisplayName() const;
    const std::string& RestoringAvatar() const;
    void HandleWallpaper(const ui::WallpaperPageCommand&);
    // Native gallery supplies an explicit target, independent of the detail selection.
    bool SetWallpaperLike(std::string id, bool liked);
    void RecordWallpaperDownload(std::string id, std::string sourceUrl);
    void AuthorizeWallpaperDownload(std::string id, std::string sourceUrl, std::function<void(std::string)> completed);
    // UI thread callback: error code, optional short-lived URL for this transfer only.
    using WallpaperDelivery = std::function<void(std::string, std::string)>;
    void AuthorizeWallpaperDelivery(std::string id, std::string sourceUrl, WallpaperDelivery completed);
    std::wstring WallpaperState() const;
    void Shutdown();
    bool HasWork() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
