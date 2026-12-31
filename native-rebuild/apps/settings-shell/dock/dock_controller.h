#pragma once

#include "apps/shell/dock_session.h"
#include <string_view>

namespace lume::platform::windows {
class SystemMediaSession;
namespace desktop_level { class Watcher; }
}

namespace lume::remake {

struct DockControllerOptions {
    bool verification = false;
    bool watchDesktop = true;
    settings::IFileStore* files = nullptr;
    std::function<std::vector<platform::windows::DisplayMonitor>()> monitors;
    std::function<bool(const std::string&, const std::string&)> remapOrganizer;
    platform::windows::MinimizeAnimationScope animationScope;
    std::function<void(shell::DockSettingsSection, HWND, POINT)> openSectionSettings;
};

// All methods run on the shell's UI thread. Notifications only post back to
// that thread. Refresh retires a session closed from its own native menu.
class DockController final {
public:
    DockController();
    ~DockController();
    DockController(const DockController&) = delete;
    DockController& operator=(const DockController&) = delete;

    bool Initialize(HINSTANCE instance, const std::string& preferencesPath,
        std::function<void()> changed, std::function<void()> openManager,
        std::function<void()> openSettings, std::function<bool()> managerVisible,
        std::function<HWND()> managerWindow, bool english = false,
        DockControllerOptions options = {});
    void Shutdown();
    void Refresh();
    void SetEnglish(bool english);
    void SetLanguage(std::string_view language);
    void SetNotificationAreaReveal(std::function<void()> reveal);
    bool Enabled() const;
    bool Running() const;
    HWND Handle() const;
    static const dock::Preferences& Defaults();
    const dock::Preferences& Snapshot() const;
    const std::vector<platform::windows::DisplayMonitor>& Monitors() const;
    const std::string& Error() const;
    bool Apply(const dock::Preferences& preferences);
    bool SetEnabled(bool enabled);
    bool ResetAppearance();
    bool ToggleLaunchpad();
    bool OpenLaunchpad(HMONITOR monitor);
    bool RemapItemPaths(const std::string& from, const std::string& to);
    bool AddPath(const std::string& path, bool launchpad);
    void SetSummonCapturing(bool capturing);
    bool SummonHotkeyRegistered() const;
    void SetLaunchpadHotkeyCapturing(bool capturing);
    bool LaunchpadHotkeyRegistered() const;

private:
    bool Load();
    bool Start(const dock::Preferences* requested = nullptr);
    void Stop();
    void Notify();
    std::optional<shell::NowPlaying> NowPlaying();
    HINSTANCE instance_ = nullptr;
    std::string preferencesPath_, language_ = "zh-CN", error_;
    DockControllerOptions options_;
    std::function<void()> changed_, openManager_, openSettings_, revealNotificationArea_;
    std::function<bool()> managerVisible_;
    std::function<HWND()> managerWindow_;
    dock::Preferences saved_;
    std::vector<platform::windows::DisplayMonitor> monitors_;
    std::unique_ptr<platform::windows::desktop_level::Watcher> watcher_;
    std::unique_ptr<platform::windows::SystemMediaSession> media_;
    std::unique_ptr<shell::DockSession> session_;
    std::string artworkKey_;
    std::shared_ptr<const platform::windows::WidgetBitmap> artwork_;
};

} // namespace lume::remake
