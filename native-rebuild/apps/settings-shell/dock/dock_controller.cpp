#include "apps/settings-shell/dock/dock_controller.h"

#include "platform/windows/control_center/control_center_window.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/dock/dock_text.h"
#include "platform/windows/dynamic_island/island_window.h"
#include "platform/windows/dynamic_island/system_media_session.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include <filesystem>
#include <utility>

namespace lume::remake {
namespace {
using namespace platform::windows;
}

DockController::DockController() = default;
DockController::~DockController() { Shutdown(); }

bool DockController::Initialize(HINSTANCE instance, const std::string& preferencesPath,
        std::function<void()> changed, std::function<void()> openManager,
        std::function<void()> openSettings, std::function<bool()> managerVisible,
        std::function<HWND()> managerWindow, bool english, DockControllerOptions options) {
    Shutdown();
    if (!std::filesystem::u8path(preferencesPath).is_absolute()) return false;
    instance_ = instance;
    preferencesPath_ = preferencesPath;
    options_ = std::move(options);
    changed_ = std::move(changed);
    openManager_ = std::move(openManager);
    openSettings_ = std::move(openSettings);
    managerVisible_ = std::move(managerVisible);
    managerWindow_ = std::move(managerWindow);
    SetLanguage(english ? "en" : "zh-CN");
    try {
        if (!Load()) return false;
        return !saved_.enabled || Start();
    } catch (...) {
        error_ = "runtime";
        Stop();
        return false;
    }
}

const dock::Preferences& DockController::Defaults() {
    static const auto defaults = [] {
        dock::Preferences prefs;
        prefs.enabled = true;
        prefs.animation = true;
        prefs.summonEnabled = true;
        prefs.summonShortcutCode = dock::DefaultSummonShortcutCode;
        prefs.summonShortcutDefaulted = true;
        return prefs;
    }();
    return defaults;
}

bool DockController::Load() {
    saved_ = {};
    error_.clear();
    LocalSettingsFileStore local;
    auto& files = options_.files ? *options_.files : local;
    bool invalid = false;
    for (const auto& path : {preferencesPath_, preferencesPath_ + ".bak"}) {
        if (!files.Exists(path)) continue;
        std::string bytes;
        dock::Preferences loaded;
        if (files.ReadBounded(path, dock::MaxPreferencesBytes, bytes) &&
            dock::Decode(bytes, loaded, dock_sources::PathKey, Defaults().animation)) {
            saved_ = std::move(loaded);
            return true;
        }
        invalid = true;
    }
    if (invalid) error_ = "load";
    else saved_ = Defaults();
    return !invalid;
}

bool DockController::Start(const dock::Preferences* requested) {
    if (session_) return session_->Running();
    if (!instance_ || preferencesPath_.empty()) return false;
    if (requested && !dock::Valid(*requested, dock_sources::PathKey)) return false;
    const bool needsRuntime = !requested || requested->enabled;
    try {
        shell::DockSessionOptions options;
        options.preferencesPath = preferencesPath_;
        options.verification = options_.verification;
        options.preserveEdgeSummon = true;
        options.defaultAnimation = Defaults().animation;
        options.deferAnimationStartup = true;
        options.managerWindow = managerWindow_;
        options.openSectionSettings = options_.openSectionSettings;
        options.monitors = options_.monitors;
        options.animationScope = options_.animationScope;
        if (options.animationScope.directory.empty()) {
            wchar_t executable[32768]{};
            const auto count = GetModuleFileNameW(nullptr, executable, 32768);
            if (count && count < 32768)
                options.animationScope.directory = std::filesystem::path(executable).parent_path().wstring();
        }
        options.beforeNotificationArea = [this] {
            if (revealNotificationArea_) revealNotificationArea_();
        };
        if (needsRuntime && !options_.verification) {
            media_ = std::make_unique<SystemMediaSession>();
            options.nowPlaying = [this] { return NowPlaying(); };
        }
        if (needsRuntime && options_.watchDesktop) {
            watcher_ = std::make_unique<desktop_level::Watcher>();
            if (!watcher_->Start(instance_)) {
                error_ = "runtime";
                Stop();
                return false;
            }
        }
        session_ = std::make_unique<shell::DockSession>(instance_, std::move(options),
            [this](const std::wstring&, bool) { Notify(); }, openManager_, openSettings_,
            managerVisible_, options_.files);
        session_->SetItemRenamedHandler(options_.remapOrganizer);
        bool ok = false;
        if (requested) ok = session_->Apply(*requested);
        else if (session_->Snapshot().enabled) ok = session_->Restore();
        else {
            // A fresh session has the shared core's disabled defaults. Use the
            // remake defaults only for this first start, not a user's re-enable.
            auto next = saved_.enabled ? saved_ : session_->Snapshot();
            next.enabled = true;
            ok = session_->Apply(next);
        }
        if (ok) {
            saved_ = session_->Snapshot();
            error_.clear();
            if (!needsRuntime) Stop();
            return true;
        }
        error_ = session_->Error();
    } catch (...) {
        error_ = "runtime";
    }
    Stop();
    return false;
}

void DockController::Stop() {
    if (session_) {
        saved_ = session_->Snapshot();
        session_->Shutdown();
    }
    session_.reset();
    media_.reset();
    artwork_.reset();
    artworkKey_.clear();
    watcher_.reset();
}

void DockController::Shutdown() {
    changed_ = {};
    Stop();
    saved_ = {};
    monitors_.clear();
    error_.clear();
    openManager_ = {};
    openSettings_ = {};
    managerVisible_ = {};
    managerWindow_ = {};
    revealNotificationArea_ = {};
    preferencesPath_.clear();
    instance_ = nullptr;
}

void DockController::Notify() { if (changed_) changed_(); }

void DockController::Refresh() {
    if (session_ && !session_->Snapshot().enabled) {
        error_ = session_->Error();
        Stop();
    } else if (session_) {
        session_->Refresh();
        saved_ = session_->Snapshot();
    }
    // Display inventory is read while settings are visible or after an
    // actual display event. A disabled Dock has no background polling.
    monitors_ = options_.monitors ? options_.monitors() : ConnectedDisplayMonitors();
}

void DockController::SetEnglish(bool english) { SetLanguage(english ? "en" : "zh-CN"); }
void DockController::SetLanguage(std::string_view language) {
    language_ = language == "en" ? "en" : language == "zh-TW" ? "zh-TW" : "zh-CN";
    dock_ui::SetLanguage(language_);
    ControlCenterWindow::SetLanguage(language_);
    if (session_) session_->RefreshLanguage();
}
void DockController::SetNotificationAreaReveal(std::function<void()> reveal) {
    revealNotificationArea_ = std::move(reveal);
}

bool DockController::Enabled() const { return Snapshot().enabled; }
bool DockController::Running() const { return session_ && session_->Running(); }
HWND DockController::Handle() const { return session_ ? session_->Handle() : nullptr; }
const dock::Preferences& DockController::Snapshot() const { return session_ ? session_->Snapshot() : saved_; }
const std::vector<DisplayMonitor>& DockController::Monitors() const {
    return session_ ? session_->Monitors() : monitors_;
}
const std::string& DockController::Error() const { return session_ ? session_->Error() : error_; }

bool DockController::Apply(const dock::Preferences& preferences) {
    if (!session_) {
        // An unavailable runtime must still allow disabling saved startup
        // intent. A disabled transaction creates no Dock windows or workers.
        const bool ok = Start(&preferences);
        Notify();
        return ok;
    }
    const bool ok = session_->Apply(preferences);
    saved_ = session_->Snapshot();
    if (ok) error_.clear();
    Notify();
    return ok;
}

bool DockController::SetEnabled(bool enabled) {
    if (enabled) {
        if (Enabled() && Running()) return true;
        if (session_) Stop();
        const bool ok = Start();
        Notify();
        return ok;
    }
    if (!Enabled()) return true;
    auto next = Snapshot();
    next.enabled = false;
    if (!Apply(next)) return false;
    // A native menu's Notify may still be on its session's stack. The posted
    // shell refresh owns destruction after that callback returns.
    return true;
}

bool DockController::ResetAppearance() {
    if (!session_) return false;
    const bool ok = session_->ResetAppearance();
    saved_ = session_->Snapshot();
    Notify();
    return ok;
}

bool DockController::RemapItemPaths(const std::string& from, const std::string& to) {
    if (session_) return session_->RemapItemPaths(from, to);
    auto next = saved_;
    const auto change = dock::RenameItemPaths(next, from, to, dock_sources::PathKey);
    return change == dock::Change::Unchanged || (change == dock::Change::Changed && Apply(next));
}

bool DockController::AddPath(const std::string& path, bool launchpad) {
    if (session_) {
        const bool ok = session_->AddPath(path, launchpad);
        saved_ = session_->Snapshot();
        return ok;
    }
    auto next = saved_;
    const auto change = launchpad ? dock::Add(next, {path}, dock_sources::PathKey)
                                 : dock::Pin(next, path, dock_sources::PathKey);
    if (change == dock::Change::Unchanged) return true;
    if (change != dock::Change::Changed) {
        error_ = change == dock::Change::Limit ? "limit" : "invalid";
        Notify();
        return false;
    }
    return Apply(next);
}

bool DockController::ToggleLaunchpad() {
    const bool ok = session_ && session_->ToggleLaunchpad();
    if (!ok) Notify();
    return ok;
}
bool DockController::OpenLaunchpad(HMONITOR monitor) {
    return session_ && session_->OpenLaunchpad(monitor);
}
void DockController::SetSummonCapturing(bool capturing) {
    if (session_) session_->SetSummonCapturing(capturing);
}
bool DockController::SummonHotkeyRegistered() const {
    return session_ && session_->SummonHotkeyRegistered();
}
bool DockController::LaunchpadHotkeyRegistered() const {
    return session_ && session_->LaunchpadHotkeyRegistered();
}
void DockController::SetLaunchpadHotkeyCapturing(bool capturing) {
    if (session_) session_->SetLaunchpadHotkeyCapturing(capturing);
}

std::optional<shell::NowPlaying> DockController::NowPlaying() {
    if (!media_) return {};
    const auto media = media_->Snapshot();
    if (!media || media->app.empty() || media->artwork.empty()) return {};
    if (artworkKey_ != media->artwork) {
        artworkKey_ = media->artwork;
        artwork_ = DecodeMediaArtwork(artworkKey_);
    }
    return artwork_ ? std::optional<shell::NowPlaying>{{media->app, artwork_}} : std::nullopt;
}

} // namespace lume::remake
