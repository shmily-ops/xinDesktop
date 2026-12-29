#pragma once

#include "apps/settings-shell/taskbar/taskbar_defaults.h"
#include "platform/windows/taskbar/taskbar_runtime.h"
#include <windows.h>
#include <functional>
#include <memory>

namespace lume::remake {

// Owned by the settings UI thread. The notification only schedules a refresh
// in the host, outside TaskbarSession's own window callback.
class TaskbarController final {
public:
    using Paths = platform::windows::TaskbarPaths;
    using Factory = platform::windows::TaskbarRuntime::PortFactory;
    explicit TaskbarController(settings::IFileStore* files = nullptr, Factory factory = {});
    ~TaskbarController();
    TaskbarController(const TaskbarController&) = delete;
    TaskbarController& operator=(const TaskbarController&) = delete;

    bool Initialize(HINSTANCE, const Paths&, std::function<void()> changed);
    bool Shutdown();
    void Refresh();
    // Only the shared runtime needs an aggregate enabled bit. It is always
    // derived from the two independent effects in the remake.
    static constexpr taskbar::Preferences Defaults() {
        return DefaultTaskbarPreferences();
    }
    const taskbar::Preferences& Preferences() const;
    const platform::windows::TaskbarRuntimeStatus& Status() const;
    bool Running() const;
    bool Busy() const;
    bool HasWork() const;
    bool HasRecovery() const;
    bool RevealForTray();
    bool Apply(taskbar::Preferences);
    bool SetTransparent(bool);
    bool SetAutoHide(bool);
    bool SetHideBehavior(taskbar::HideBehavior);
    bool ResetHiding();
    bool Retry();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lume::remake
