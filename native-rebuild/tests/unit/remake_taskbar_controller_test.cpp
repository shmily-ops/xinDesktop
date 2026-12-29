#include "apps/settings-shell/taskbar/taskbar_controller.h"
#include "core/taskbar/taskbar_store.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
using namespace lume;
using namespace lume::taskbar;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class MemoryFiles final : public settings::IFileStore {
public:
    bool Exists(const std::string& path) const override {
        std::lock_guard lock(mutex);
        return values.count(path) != 0;
    }
    bool Read(const std::string& path, std::string& value) const override {
        std::lock_guard lock(mutex);
        const auto found = values.find(path);
        if (found == values.end()) return false;
        value = found->second;
        return true;
    }
    bool Write(const std::string& path, const std::string& value) override {
        std::lock_guard lock(mutex);
        if (failWrites) return false;
        values[path] = value;
        return true;
    }
    bool Rename(const std::string& from, const std::string& to) override {
        std::lock_guard lock(mutex);
        const auto found = values.find(from);
        if (failWrites || found == values.end()) return false;
        values[to] = std::move(found->second);
        values.erase(found);
        return true;
    }
    bool Remove(const std::string& path) override {
        std::lock_guard lock(mutex);
        values.erase(path);
        return true;
    }
    std::atomic_bool failWrites{false};
    mutable std::mutex mutex;
    std::map<std::string, std::string> values;
};

struct PortState {
    std::atomic<unsigned> factories{0}, acquires{0}, starts{0}, stops{0}, hides{0}, restores{0};
    std::atomic_bool hide{false}, core{false}, block{false}, restoreFailure{false};
    std::atomic<Error> acquireError{Error::None}, coreError{Error::None};
};

class Port final : public ITaskbarPort {
public:
    Port(std::shared_ptr<PortState> state, const std::atomic_bool& cancel)
        : state_(std::move(state)), cancel_(cancel) {}
    Error Acquire(bool, Mode& mode) override {
        ++state_->acquires;
        while (state_->block && !cancel_) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (cancel_) return Error::Cancelled;
        mode = Mode::Windows11X64;
        return state_->acquireError;
    }
    void Release() override {}
    Error ReadAutoHide(bool& value) override { value = state_->hide; return Error::None; }
    Error SetAutoHide(bool value) override {
        if (!value && state_->restoreFailure) return Error::ApplyAutoHide;
        state_->hide = value;
        return Error::None;
    }
    Error ReadVisibility(std::vector<Visibility>& out) override {
        Visibility value;
        value.window = 1;
        value.process = 2;
        value.processCreated = 3;
        out = {value};
        return Error::None;
    }
    Error Hide(const Visibility&) override { ++state_->hides; return Error::None; }
    RestoreResult RestoreVisibility(const Visibility&) override {
        ++state_->restores;
        return RestoreResult::Restored;
    }
    Error ReadClassic(std::vector<Appearance>&) override { return Error::Unsupported; }
    Error MakeTransparent(const Appearance&) override { return Error::Unsupported; }
    RestoreResult RestoreAppearance(const Appearance&) override { return RestoreResult::Restored; }
    Error StartCore() override {
        ++state_->starts;
        if (state_->coreError != Error::None) return state_->coreError;
        state_->core = true;
        return Error::None;
    }
    bool CoreAlive() const override { return state_->core; }
    TransparencyStatus Transparency() const override {
        TransparencyStatus value;
        value.effectStatus = state_->core ? "applied" : "inactive";
        value.taskbarType = "xaml";
        value.stage = "fixture";
        value.registeredTaskbars = value.backgrounds = value.appliedTaskbars = state_->core ? 1u : 0u;
        return value;
    }
    Error StopCore(bool) override { ++state_->stops; state_->core = false; return Error::None; }

private:
    std::shared_ptr<PortState> state_;
    const std::atomic_bool& cancel_;
};

auto Factory(const std::shared_ptr<PortState>& state) {
    return [state](const auto& paths, const std::atomic_bool& cancel) {
        Check(!paths.allowSystemEffects, "every controller fixture disables system effects");
        ++state->factories;
        return std::make_unique<Port>(state, cancel);
    };
}

template<class Predicate> void Wait(remake::TaskbarController& controller, Predicate ready) {
    const auto until = GetTickCount64() + 5000;
    for (;;) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        controller.Refresh();
        if (ready()) return;
        Check(GetTickCount64() < until, "controller operation completes within fixture deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

platform::windows::TaskbarPaths Paths(const char* name) {
    // The memory store uses this absolute path only as a key.
    const auto root = std::filesystem::temp_directory_path() / L"lume-remake-taskbar-fixture";
    return {(root / name / "taskbar.json").u8string(), root / "payload", root / name / "cache", false};
}

void DisabledAndPersistence() {
    MemoryFiles files;
    const auto port = std::make_shared<PortState>();
    remake::TaskbarController controller(&files, Factory(port));
    const auto paths = Paths("preferences");
    unsigned changed = 0;
    Record legacy;
    legacy.preferences = {false, true, true, HideBehavior::FullyHidden};
    Check(RecordStore(files).Save(paths.stateFile, legacy), "seed both presets behind an old disabled master switch");
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, [&] { ++changed; }), "initialize disabled profile");
    const Preferences off{false, false, false, HideBehavior::FullyHidden};
    Check(controller.Preferences() == off && controller.Status().state.preferences == off &&
        !controller.HasWork() && !port->factories && RecordStore(files).Load(paths.stateFile).record.preferences == legacy.preferences,
        "legacy disabled profile starts with both effects off without starting Windows services or rewriting the file");
    files.failWrites = true;
    Check(!controller.SetHideBehavior(HideBehavior::AutoHide) && controller.Preferences() == off &&
        controller.Status().state.error == Error::Save, "failed inactive write retains committed preference");
    files.failWrites = false;
    Check(controller.Retry() && changed >= 2 && controller.Status().state.error == Error::None &&
        controller.Preferences().hideBehavior == HideBehavior::AutoHide && !port->factories,
        "inactive retry saves the new mode while leaving both effects off");
    Check(controller.Shutdown(), "disabled shutdown succeeds");
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, {}) &&
        controller.Preferences() == Preferences{false, false, false, HideBehavior::AutoHide} &&
        !port->factories, "saved inactive options take precedence over new defaults");
    Check(controller.ResetHiding(), "reset just the hiding group");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(controller.Preferences() == Preferences{true, false, true, HideBehavior::FullyHidden} &&
        port->hide && !port->starts, "hiding reset enables full hiding without transparency");
    Check(controller.Shutdown() && !port->hide, "shutdown restores Windows after hide-only mode");
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, {}), "restart hide-only profile");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(port->hide && !port->starts && controller.Status().state.fullyHidden,
        "a saved enabled profile honors independent switches");
    Check(controller.SetAutoHide(false), "disable the only effect");
    Wait(controller, [&] { return !controller.HasWork(); });
    Check(!port->hide && controller.Preferences() == off, "disabling the last effect releases the runtime");
    Check(controller.SetTransparent(true), "start only transparency");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(port->core && !port->hide && controller.Preferences() == Preferences{true, true, false, HideBehavior::FullyHidden},
        "enabling transparency does not re-enable hiding");
    Check(controller.Shutdown() && !port->core, "transparency-only shutdown restores Windows");
}

void AsyncAndRecovery() {
    MemoryFiles files;
    const auto port = std::make_shared<PortState>();
    remake::TaskbarController controller(&files, Factory(port));
    const auto paths = Paths("active");
    port->block = true;
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, {}) && controller.Busy() &&
        controller.Preferences() == Preferences{true, true, true, HideBehavior::FullyHidden},
        "first launch asynchronously submits both independent defaults");
    Check(!controller.SetTransparent(false), "busy controls reject duplicate edits");
    port->block = false;
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    const auto hidden = RecordStore(files).Load(paths.stateFile).record;
    Check(!port->starts && !port->core && !hidden.ownsCore && hidden.preferences.transparentTaskbar &&
        controller.Preferences().transparentTaskbar && controller.Status().transparency.effectStatus == "inactive" &&
        controller.Status().transparency.stage == "fully-hidden",
        "fully hidden taskbars keep the transparency preference without launching the renderer");
    Check(controller.Status().state.fullyHidden && port->hide && port->hides > 0,
        "first enable applies full hiding without editing any additional controls");
    Check(controller.SetHideBehavior(HideBehavior::AutoHide), "choose ordinary auto-hide");
    Wait(controller, [&] { return !controller.Busy() && controller.Status().state.effectiveAutoHide; });
    const auto restores = port->restores.load();
    Check(restores == 1 && !controller.Status().state.fullyHidden, "ordinary mode restores hidden windows");
    Check(port->starts == 1 && port->core && controller.Status().transparency.effectStatus == "applied",
        "ordinary auto-hide starts the requested transparency renderer");
    Check(controller.RevealForTray(), "ordinary auto-hide allows temporary tray access");
    Wait(controller, [&] { return !controller.Busy() && !port->hide; });
    Check(controller.SetHideBehavior(HideBehavior::FullyHidden), "accept complete hiding");
    Wait(controller, [&] { return !controller.Busy(); });
    Check(controller.Status().state.fullyHidden && port->hide && port->hides > 0,
        "complete hiding immediately supersedes unexpired tray access");
    Check(!port->core && port->stops == 1 && controller.Preferences().transparentTaskbar &&
        !RecordStore(files).Load(paths.stateFile).record.ownsCore,
        "fully hiding again stops the active renderer and clears only its ownership");
    const auto revision = controller.Status().revision;
    Check(controller.RevealForTray() && controller.RevealForTray(), "repeated Dock tray requests succeed");
    Wait(controller, [&] { return !controller.Busy(); });
    Check(controller.Status().revision == revision && port->hide && !port->core && port->restores == restores &&
        controller.Status().state.fullyHidden && RecordStore(files).Load(paths.stateFile).record.hiddenTaskbars.size() == 1,
        "opening the tray never restores the taskbar or clears its recovery information");
    Check(controller.SetHideBehavior(HideBehavior::AutoHide), "return to ordinary auto-hide");
    Wait(controller, [&] { return !controller.Busy(); });
    Check(port->hide && port->restores == restores + 1 && controller.Status().state.effectiveAutoHide &&
        port->core && port->starts == 2 && controller.Status().transparency.effectStatus == "applied",
        "leaving complete hiding restarts transparency without resuming the previous tray request");
    Check(controller.SetAutoHide(false), "turn off hiding before reset");
    Wait(controller, [&] { return !controller.Busy() && !controller.Preferences().autoHideTaskbar; });
    Check(!port->hide, "turning off hiding restores Windows auto-hide");
    Check(controller.ResetHiding(), "reset hiding without changing transparency");
    Wait(controller, [&] { return !controller.Busy(); });
    Check(controller.Preferences().enabled && controller.Preferences().transparentTaskbar &&
        controller.Status().state.fullyHidden && port->hide && !port->core, "enabled reset reapplies full hiding");
    files.failWrites = true;
    Check(controller.SetTransparent(false), "worker accepts a write before storage failure");
    Wait(controller, [&] { return !controller.Busy() && controller.Status().state.error == Error::Save; });
    Check(controller.Preferences().transparentTaskbar, "async failed save returns to committed preference");
    files.failWrites = false;
    Check(controller.Retry(), "retry failed transaction");
    Wait(controller, [&] { return !controller.Busy() && controller.Running() && controller.Status().state.error == Error::None; });
    Check(!controller.Preferences().transparentTaskbar && !port->core && port->hide,
        "retry applies the rejected edit and leaves hiding active");
    Check(controller.SetTransparent(true), "turn transparency on alongside hiding");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(controller.Preferences().transparentTaskbar && !port->core && port->starts == 2,
        "enabling transparency while hidden records the preference without starting the renderer");
    Check(controller.Shutdown() && !port->core && !port->hide, "exit restores effects");
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, {}), "restore saved enabled state");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(controller.Status().state.fullyHidden && port->hide && !port->core && port->starts == 2 &&
        controller.Preferences().transparentTaskbar, "relaunch restores full hiding with dormant transparency");
    Check(controller.SetAutoHide(false), "stop hiding the restored taskbar");
    Wait(controller, [&] { return !controller.Busy() && !port->hide; });
    Check(port->core && port->starts == 3 && controller.Preferences().enabled &&
        controller.Status().transparency.effectStatus == "applied", "disabling hiding restores transparency");
    Check(controller.SetTransparent(false), "stop the last effect");
    Wait(controller, [&] { return !controller.HasWork() && !controller.Busy(); });
    Check(!controller.Preferences().enabled && !controller.HasRecovery() && !port->core,
        "disabling commits state and releases runtime");
}

void FailuresAndIsolation() {
    MemoryFiles files;
    const auto port = std::make_shared<PortState>();
    remake::TaskbarController controller(&files, Factory(port));
    const auto paths = Paths("conflict");
    port->acquireError = Error::Busy;
    Check(controller.Initialize(GetModuleHandleW(nullptr), paths, {}), "ownership failure is asynchronous");
    Wait(controller, [&] { return !controller.Busy() && controller.Status().state.error == Error::Busy; });
    Check(controller.Preferences() == Preferences{true, true, true, HideBehavior::FullyHidden} &&
        !controller.Running() && !port->starts && !files.Exists(paths.stateFile),
        "ownership conflict leaves fresh defaults retryable and the journal untouched");
    port->acquireError = Error::None;
    port->coreError = Error::CoreAccessDenied;
    Check(controller.Retry(), "explicit request retries ownership");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(port->hide && !port->starts && controller.Status().state.error == Error::None,
        "a dormant renderer cannot prevent recovery of full hiding");
    Check(controller.SetHideBehavior(HideBehavior::AutoHide), "resume transparency with a failing renderer");
    Wait(controller, [&] { return !controller.Busy() && controller.Status().state.error == Error::CoreAccessDenied; });
    Check(controller.Preferences().transparentTaskbar && !controller.Running() && port->hide && !port->core &&
        controller.Status().transparency.effectStatus == "failed",
        "transparency failure leaves the independent hide request in effect");
    port->coreError = Error::None;
    Check(controller.Retry(), "retry failed transparency after access is restored");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(port->core && port->hide && controller.Status().transparency.effectStatus == "applied" &&
        controller.Status().state.error == Error::None, "retry resumes transparency alongside auto-hide");
    Check(controller.SetTransparent(false), "disable the recovered transparency service");
    Wait(controller, [&] { return !controller.Busy() && controller.Running(); });
    Check(!port->core && port->hide && controller.Status().state.error == Error::None, "hiding alone stays active");
    Check(controller.SetAutoHide(false), "stop hiding");
    Wait(controller, [&] { return !controller.Busy() && !controller.HasWork(); });
    Check(controller.Shutdown(), "failed initialization cleanup");

    Record pending;
    pending.preferences = {false, true, true, HideBehavior::FullyHidden};
    pending.ownsAutoHide = true;
    pending.originalAutoHide = false;
    const auto recoveryPaths = Paths("recovery");
    Check(RecordStore(files).Save(recoveryPaths.stateFile, pending), "seed isolated durable recovery");
    port->hide = true;
    port->restoreFailure = true;
    port->coreError = Error::None;
    Check(controller.Initialize(GetModuleHandleW(nullptr), recoveryPaths, {}) &&
        controller.Preferences() == Preferences{false, false, false, HideBehavior::FullyHidden},
        "pending restoration never presents dormant legacy presets as enabled");
    Wait(controller, [&] { return !controller.Busy() && controller.HasRecovery(); });
    Check(controller.Preferences() == Preferences{false, false, false, HideBehavior::FullyHidden} &&
        controller.Status().state.error == Error::ApplyAutoHide,
        "failed restoration keeps the legacy master off and retains the recovery journal");
    port->restoreFailure = false;
    Check(controller.Retry(), "retry restoration");
    Wait(controller, [&] { return !controller.HasWork() && !controller.HasRecovery(); });
    Check(!port->hide && controller.Status().state.error == Error::None, "successful recovery releases ownership");
    Check(!RecordStore(files).Load(paths.stateFile).record.preferences.enabled,
        "separate profile does not alter original preferences");

    const auto invalid = Paths("invalid");
    Check(files.Write(invalid.stateFile, "{}"), "seed malformed profile");
    Check(!controller.Initialize(GetModuleHandleW(nullptr), invalid, {}) &&
        controller.Status().state.error == Error::Load && !controller.SetTransparent(true) &&
        !controller.Preferences().enabled && !controller.Retry(),
        "malformed settings remain untouched and block system mutation");
    Record repaired;
    repaired.preferences = {false, true, false, HideBehavior::AutoHide};
    Check(RecordStore(files).Save(invalid.stateFile, repaired) && controller.Retry() &&
        !controller.HasWork() && !controller.Preferences().transparentTaskbar &&
        controller.Status().state.error == Error::None, "retry reloads repaired settings without applying an inactive preset");
}
} // namespace

int main() {
    try {
        DisabledAndPersistence();
        AsyncAndRecovery();
        FailuresAndIsolation();
        std::cout << "remake taskbar controller checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
