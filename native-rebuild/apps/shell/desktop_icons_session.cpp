#include "apps/shell/desktop_icons_session.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <atomic>

namespace lume::shell {
using namespace platform::windows;
namespace {
constexpr UINT ChangedMessage = WM_APP + 137;
const char* ErrorName(DesktopIconsError error) {
    switch (error) {
        case DesktopIconsError::None: return "";
        case DesktopIconsError::Save: return "save";
        case DesktopIconsError::Rollback: return "rollback";
        case DesktopIconsError::InputBusy: return "input-busy";
        case DesktopIconsError::Visibility: return "visibility";
        case DesktopIconsError::Startup: return "runtime";
    }
    return "runtime";
}
}
struct DesktopIconsSession::Impl {
    Impl(HINSTANCE instance, std::string path, Notify notify, settings::IFileStore* files,
         DesktopIconsRuntime::Discover discover, DesktopIconsRuntime::Observe observe)
        : instance(instance), path(std::move(path)), notify(std::move(notify)), store(files ? *files : localFiles),
          loaded(store.Load(this->path)), preferences(loaded.value), runtime(std::move(discover), std::move(observe)) {}
    bool EnsureWindow() {
        if (window) return true;
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = instance;
        wc.lpfnWndProc = WindowProc; wc.lpszClassName = L"LumeDesktopIconsSession";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            error = DesktopIconsError::Startup; return false;
        }
        window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                                 HWND_MESSAGE, nullptr, instance, this);
        if (!window) error = DesktopIconsError::Startup;
        posted = false;
        return window != nullptr;
    }
    ~Impl() { notify = {}; Shutdown(); }
    DesktopIconsCallbacks Callbacks() {
        const HWND receiver = window;
        return {
            [this](const auto& next) {
                const bool saved = store.Save(path, next);
                if (saved) ++saves;
                return saved;
            },
            [this, receiver] {
                if (!posted.exchange(true) && !PostMessageW(receiver, ChangedMessage, 0, 0))
                    posted = false;
            }
        };
    }
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self && message == ChangedMessage) {
            self->posted = false;
            if (!self->applying && !self->stopped && self->notify) {
                self->notify(self->State(), false);
            }
            return 0;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
    bool Restore(bool enabledWhenFresh) {
        if (stopped) return false;
        if (restored) return error == DesktopIconsError::None;
        restored = true;
        if (loaded.state == desktop_icons::LoadState::Fresh && !saves.load())
            preferences.enabled = enabledWhenFresh;
        if (!preferences.enabled) return true;
        if (!EnsureWindow()) return false;
        applying = true;
        const bool ok = runtime.Start(preferences, Callbacks());
        applying = false;
        if (!ok) error = runtime.Snapshot().error;
        return ok;
    }
    DesktopIconsStatus Snapshot() const {
        auto state = runtime.Snapshot();
        if (!state.running) state.preferences = preferences;
        if (error != DesktopIconsError::None) state.error = error;
        else if (!state.preferences.enabled && !state.pendingRestores) state.error = DesktopIconsError::None;
        return {state, saves.load() ? desktop_icons::LoadState::Loaded : loaded.state};
    }
    std::wstring State(bool completed = false, bool saved = false) const {
        const auto [state, load] = Snapshot();
        const auto& p = state.preferences;
        const char* loadName = load == desktop_icons::LoadState::Loaded ? "loaded" :
            load == desktop_icons::LoadState::Recovered ? "recovered" :
            load == desktop_icons::LoadState::Failed ? "failed" : "fresh";
        const auto value = nlohmann::json{
            {"version", 1}, {"type", "icons-state"}, {"enabled", p.enabled}, {"running", state.running},
            {"enableAutoHide", p.enableAutoHide}, {"autoHideDelay", p.autoHideDelay},
            {"showIconsOnAnyInput", p.showIconsOnAnyInput}, {"manuallyHidden", p.manuallyHidden},
            {"desktops", state.desktops}, {"autoHidden", state.autoHidden},
            {"pendingRestores", state.pendingRestores},
            {"loadStatus", loadName}, {"error", ErrorName(state.error)},
            // "applied" is the command reply discriminator, not a success flag.
            // saved reports persistence; error reports the independent runtime result.
            {"result", completed ? "applied" : "snapshot"}, {"saved", saved}
        }.dump();
        return std::wstring(value.begin(), value.end()); // Protocol contains ASCII only.
    }
    bool Apply(desktop_icons::Preferences next) {
        if (stopped || applying || !desktop_icons::Valid(next)) return false;
        if (next.enabled && !EnsureWindow()) return false;
        const auto before = runtime.Snapshot();
        const auto previous = before.running ? before.preferences : preferences;
        next.manuallyHidden = previous.manuallyHidden;
        applying = true;
        bool saved = false;
        if (next.enabled) {
            if (before.running) saved = runtime.Configure(next);
            else saved = runtime.Start(next, Callbacks(), true);
            if (!saved) error = runtime.Snapshot().error;
        } else {
            if (!runtime.Stop()) error = DesktopIconsError::Rollback;
            else if (store.Save(path, next)) { ++saves; saved = true; }
            else {
                error = DesktopIconsError::Save;
                if (before.running && !runtime.Start(previous, Callbacks())) error = DesktopIconsError::Rollback;
            }
        }
        if (saved) {
            preferences = next;
            if (next.enabled) preferences = runtime.Snapshot().preferences;
            error = DesktopIconsError::None;
            if (!next.enabled && window) { DestroyWindow(window); window = nullptr; }
        } else {
            preferences = previous;
            if (error == DesktopIconsError::None) error = DesktopIconsError::Startup;
        }
        applying = false;
        return saved;
    }
    std::optional<std::wstring> HandlePage(ui::PageCommand command) {
        if (stopped || applying) return {};
        if (command == ui::PageCommand::Ready) return State();
        const auto state = runtime.Snapshot();
        auto next = state.running ? state.preferences : preferences;
        const auto numeric = static_cast<int>(command);
        if (numeric >= static_cast<int>(ui::PageCommand::IconsDelayFirst) &&
            numeric <= static_cast<int>(ui::PageCommand::IconsDelayLast)) {
            next.autoHideDelay = numeric - static_cast<int>(ui::PageCommand::IconsDelayFirst) + 3;
        } else switch (command) {
            case ui::PageCommand::IconsEnable: next.enabled = true; break;
            case ui::PageCommand::IconsDisable: next.enabled = false; break;
            case ui::PageCommand::IconsAutoHideOn: next.enableAutoHide = true; break;
            case ui::PageCommand::IconsAutoHideOff: next.enableAutoHide = false; break;
            case ui::PageCommand::IconsRestoreOn: next.showIconsOnAnyInput = true; break;
            case ui::PageCommand::IconsRestoreOff: next.showIconsOnAnyInput = false; break;
            case ui::PageCommand::IconsReset: {
                const bool enabled = next.enabled, manual = next.manuallyHidden;
                next = {}; next.enabled = enabled; next.manuallyHidden = manual; break;
            }
            default: return {};
        }
        const bool saved = Apply(next);
        return State(true, saved);
    }
    bool Shutdown() {
        stopped = true;
        const bool ok = runtime.Stop();
        if (window) { DestroyWindow(window); window = nullptr; }
        return ok;
    }
    HINSTANCE instance;
    std::string path;
    DesktopIconsError error = DesktopIconsError::None;
    Notify notify;
    LocalSettingsFileStore localFiles;
    desktop_icons::PreferencesStore store;
    desktop_icons::LoadedPreferences loaded;
    desktop_icons::Preferences preferences;
    std::atomic_uint saves{0};
    std::atomic_bool posted{false};
    DesktopIconsRuntime runtime;
    HWND window = nullptr;
    bool applying = false, stopped = false, restored = false;
};
DesktopIconsSession::DesktopIconsSession(HINSTANCE i, std::string p, Notify n, settings::IFileStore* f,
                                         DesktopIconsRuntime::Discover d, DesktopIconsRuntime::Observe observe)
    : impl_(std::make_unique<Impl>(i, std::move(p), std::move(n), f, std::move(d), std::move(observe))) {}
DesktopIconsSession::~DesktopIconsSession() = default;
bool DesktopIconsSession::Restore(bool enabledWhenFresh) { return impl_->Restore(enabledWhenFresh); }
DesktopIconsStatus DesktopIconsSession::Snapshot() const { return impl_->Snapshot(); }
bool DesktopIconsSession::Apply(desktop_icons::Preferences next) { return impl_->Apply(next); }
std::optional<std::wstring> DesktopIconsSession::HandlePage(ui::PageCommand c) { return impl_->HandlePage(c); }
std::wstring DesktopIconsSession::State() const { return impl_->State(); }
bool DesktopIconsSession::Running() const { return impl_->runtime.Snapshot().running; }
bool DesktopIconsSession::HasRecovery() const { return impl_->runtime.Snapshot().pendingRestores != 0; }
bool DesktopIconsSession::Shutdown() { return impl_->Shutdown(); }
}
