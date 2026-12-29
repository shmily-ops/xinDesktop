#include "apps/settings-shell/taskbar/taskbar_controller.h"
#include "apps/shell/taskbar_session.h"
#include "platform/windows/local_settings_file_store.h"

#include <filesystem>
#include <optional>
#include <utility>

namespace lume::remake {
namespace {
taskbar::Preferences EffectiveSettings(taskbar::Preferences saved, taskbar::LoadState loaded) {
    if (loaded == taskbar::LoadState::Fresh) return TaskbarController::Defaults();
    // An old master switch set to off made both effects inactive, even when
    // their checkboxes were preselected. Preserve that intent and the hide mode.
    if (loaded == taskbar::LoadState::Failed || !saved.enabled)
        saved.transparentTaskbar = saved.autoHideTaskbar = false;
    saved.enabled = saved.transparentTaskbar || saved.autoHideTaskbar;
    return saved;
}
}

struct TaskbarController::Impl {
    Impl(settings::IFileStore* supplied, Factory value)
        : files(supplied ? *supplied : localFiles), store(files), factory(std::move(value)) {}

    void Notify() const { if (changed) changed(); }
    void Refresh() {
        if (!session) return;
        status = session->Snapshot();
        status.state.preferences = EffectiveSettings(status.state.preferences, status.loaded);
        preferences = status.applying ? EffectiveSettings(session->Preferences(), taskbar::LoadState::Loaded)
                                      : status.state.preferences;
        if (!status.applying && status.state.error == taskbar::Error::None) retry.reset();
    }
    bool Start() {
        if (session) return true;
        try {
            session = std::make_unique<shell::TaskbarSession>(instance, paths,
                [this](const std::wstring&, bool) { Refresh(); Notify(); }, &files, factory);
            Refresh();
            return status.loaded != taskbar::LoadState::Failed;
        } catch (...) {
            session.reset();
            status.state.error = taskbar::Error::Watch;
            return false;
        }
    }
    bool Submit(std::optional<taskbar::Preferences> request) {
        retry = request;
        const bool accepted = request ? session->Apply(*request) : session->Restore();
        Refresh();
        if (!accepted && status.state.error == taskbar::Error::None) {
            // The session may have failed to create its message window.
            status.state.error = taskbar::Error::Watch;
            retry = request;
            if (!status.worker) session.reset();
        }
        return accepted;
    }

    platform::windows::LocalSettingsFileStore localFiles;
    settings::IFileStore& files;
    taskbar::RecordStore store;
    Factory factory;
    HINSTANCE instance = nullptr;
    Paths paths;
    std::function<void()> changed;
    std::unique_ptr<shell::TaskbarSession> session;
    std::optional<taskbar::Preferences> retry;
    taskbar::Preferences preferences = Defaults();
    platform::windows::TaskbarRuntimeStatus status;
    bool initialized = false;
};

TaskbarController::TaskbarController(settings::IFileStore* files, Factory factory)
    : impl_(std::make_unique<Impl>(files, std::move(factory))) {}
TaskbarController::~TaskbarController() { Shutdown(); }

bool TaskbarController::Initialize(HINSTANCE instance, const Paths& paths, std::function<void()> changed) {
    Shutdown();
    auto& self = *impl_;
    self.status = {};
    self.preferences = {false, false, false, taskbar::HideBehavior::FullyHidden};
    self.status.state.preferences = self.preferences;
    self.retry.reset();
    self.changed = std::move(changed);
    try {
        if (paths.stateFile.find('\0') != std::string::npos ||
            !std::filesystem::u8path(paths.stateFile).is_absolute()) {
            self.status.state.error = taskbar::Error::Load;
            self.status.loaded = taskbar::LoadState::Failed;
            return false;
        }
        self.instance = instance;
        self.paths = paths;
        const auto loaded = self.store.Load(paths.stateFile);
        self.preferences = EffectiveSettings(loaded.record.preferences, loaded.state);
        self.status.state.preferences = self.preferences;
        self.status.state.pendingRecovery = taskbar::HasRecovery(loaded.record);
        self.status.loaded = loaded.state;
        self.initialized = true;
        if (loaded.state == taskbar::LoadState::Failed) {
            self.status.state.error = taskbar::Error::Load;
            return false;
        }
        // Leave an inactive file and its old checkboxes untouched until an edit.
        if (!self.preferences.enabled && !self.status.state.pendingRecovery) return true;
        if (!self.Start()) return false;
        // Restore alone would apply the original shell's disabled defaults
        // on first run. Submit the remake defaults through the worker so it
        // acquires ownership and journals recovery before changing Windows.
        if (self.status.loaded == taskbar::LoadState::Fresh ||
            (self.status.state.active && !self.preferences.enabled))
            return self.Submit(self.preferences);
        return self.Submit(std::nullopt);
    } catch (...) {
        self.status.state.error = taskbar::Error::Load;
        self.status.loaded = taskbar::LoadState::Failed;
        return false;
    }
}

bool TaskbarController::Shutdown() {
    auto& self = *impl_;
    self.changed = {};
    const bool restored = !self.session || self.session->Shutdown();
    self.Refresh();
    self.session.reset();
    self.initialized = false;
    return restored;
}

void TaskbarController::Refresh() {
    auto& self = *impl_;
    self.Refresh();
    // The host refreshes from its posted message, after the session's callback
    // returns. Retire hooks and the message window once disabling has settled.
    if (self.session && !self.session->HasWork() && !self.preferences.enabled &&
        !self.status.state.pendingRecovery) self.session.reset();
}
const taskbar::Preferences& TaskbarController::Preferences() const { return impl_->preferences; }
const platform::windows::TaskbarRuntimeStatus& TaskbarController::Status() const { return impl_->status; }
bool TaskbarController::Running() const { return impl_->status.state.running; }
bool TaskbarController::Busy() const { return impl_->status.applying; }
bool TaskbarController::HasWork() const { return impl_->session && impl_->session->HasWork(); }
bool TaskbarController::HasRecovery() const { return impl_->status.state.pendingRecovery; }
bool TaskbarController::RevealForTray() {
    return !Preferences().autoHideTaskbar || !impl_->session || impl_->session->RevealForTray();
}

bool TaskbarController::Apply(taskbar::Preferences next) {
    auto& self = *impl_;
    if (!self.initialized || Busy() || self.status.loaded == taskbar::LoadState::Failed) return false;
    if (next.hideBehavior != taskbar::HideBehavior::AutoHide && next.hideBehavior != taskbar::HideBehavior::FullyHidden)
        return false;
    next.enabled = next.transparentTaskbar || next.autoHideTaskbar;
    if (!self.session && !next.enabled && !HasRecovery()) {
        // Editing an inactive profile only changes this shell's own file.
        // Keep the committed preference when the atomic write fails.
        auto loaded = self.store.Load(self.paths.stateFile);
        if (loaded.state == taskbar::LoadState::Failed) {
            self.status.loaded = loaded.state;
            self.status.state.error = taskbar::Error::Load;
            self.Notify();
            return false;
        }
        if (!taskbar::HasRecovery(loaded.record)) {
            loaded.record.preferences = next;
            if (!self.store.Save(self.paths.stateFile, loaded.record)) {
                self.retry = next;
                self.status.state.error = taskbar::Error::Save;
                self.Notify();
                return false;
            }
            self.preferences = next;
            self.retry.reset();
            self.status.state.preferences = next;
            self.status.state.error = taskbar::Error::None;
            self.status.loaded = taskbar::LoadState::Loaded;
            ++self.status.revision;
            self.Notify();
            return true;
        }
    }
    if (!self.Start()) { self.retry = next; self.Notify(); return false; }
    const bool accepted = self.Submit(next);
    self.Notify();
    return accepted;
}

bool TaskbarController::SetTransparent(bool value) { auto next = Preferences(); next.transparentTaskbar = value; return Apply(next); }
bool TaskbarController::SetAutoHide(bool value) { auto next = Preferences(); next.autoHideTaskbar = value; return Apply(next); }
bool TaskbarController::SetHideBehavior(taskbar::HideBehavior value) { auto next = Preferences(); next.hideBehavior = value; return Apply(next); }
bool TaskbarController::ResetHiding() {
    auto next = Preferences();
    next.autoHideTaskbar = Defaults().autoHideTaskbar;
    next.hideBehavior = Defaults().hideBehavior;
    return Apply(next);
}
bool TaskbarController::Retry() {
    auto& self = *impl_;
    if (self.initialized && self.status.loaded == taskbar::LoadState::Failed) {
        const bool ok = Initialize(self.instance, self.paths, self.changed);
        self.Notify();
        return ok;
    }
    return Apply(self.retry.value_or(Preferences()));
}
} // namespace lume::remake
