#include "apps/settings-shell/widgets/time_widget_controller.h"
#include "apps/settings-shell/widgets/desktop_defaults.h"
#include "apps/shell/widget_style_access.h"

#include "platform/windows/material/glass_scope.h"
#include <filesystem>
#include <utility>

namespace lume::remake {
namespace {
using lume::settings::ClockSettings;
using lume::settings::SettingsSnapshot;
}

TimeWidgetController::~TimeWidgetController() { Shutdown(); }

bool TimeWidgetController::Initialize(HINSTANCE instance, std::string preferencesPath,
        std::function<HWND()> owner,
        std::function<void()> changed, std::function<void()> openSettings,
        std::function<bool(uint32_t)> resetGlassScope) {
    Shutdown();
    instance_ = instance;
    preferencesPath_ = std::move(preferencesPath);
    owner_ = std::move(owner);
    changed_ = std::move(changed);
    openSettings_ = std::move(openSettings);
    resetGlassScope_ = std::move(resetGlassScope);
    error_.clear();
    if (!instance_ || preferencesPath_.empty() ||
        !std::filesystem::u8path(preferencesPath_).is_absolute()) {
        error_ = "path";
        return false;
    }
    try {
        const auto path = std::filesystem::u8path(preferencesPath_);
        desktop_defaults::Migration migration(path.parent_path(), "-" + path.filename().u8string());
        if (!migration.Complete()) {
            // Reset pre-release settings once; never read the original shell's
            // clock instances, including its paused slots and backups.
            migration.Group(path, static_cast<int>(lume::shell::WidgetInstances<lume::shell::ClockSession>::Limit),
                [this](const std::string& bytes, std::string& result, bool& enabled) {
                    SettingsSnapshot old;
                    if (!codec_.Decode(bytes, old)) return false;
                    enabled = old.clock.enabled;
                    // Every style owns its own scale, position and optional
                    // card bounds. Reset inactive profiles as well.
                    return codec_.Encode(SettingsSnapshot{}, result);
                });
            if (!migration.Commit()) { error_ = "save"; return false; }
        }
    } catch (const std::exception&) {
        error_ = "import";
        return false;
    }

    return Start(instance);
}

bool TimeWidgetController::Start(HINSTANCE instance) {
    try {
        clocks_ = std::make_unique<lume::shell::WidgetInstances<lume::shell::ClockSession>>(
            preferencesPath_, lume::ui::PageCommand::ClockInstanceFirst,
            lume::ui::PageCommand::ClockEnable,
            [this](const std::wstring& state, bool) {
                ReadError(state);
                if (changed_) changed_();
            },
            [this, instance](std::string path, lume::shell::ClockSession::Notify notify) {
                const auto initial = Load(path);
                const auto save = [this, path](const ClockSettings& value) {
                    auto next = Load(path);
                    next.clock = value;
                    return Save(path, next);
                };
                const auto open = [this, path] {
                    if (clocks_) clocks_->Show(path);
                    if (openSettings_) openSettings_();
                };
                auto session=std::make_unique<lume::shell::ClockSession>(
                    instance, initial.clock, save, std::move(notify), open,
                    lume::shell::ClockSession::Alignment::Persistent);
                session->SetMembership(member_, requestMembership_);
                session->SetWeather(weather_);
                return session;
            },
            [](const lume::shell::ClockSession& session) { return session.Snapshot().enabled; });
        clocks_->SetOwner(owner_);
        namespace scope = lume::platform::windows::glass_scope;
        clocks_->SetGlassKind(scope::Clock, resetGlassScope_,
            [this] { if (changed_) changed_(); });
        clocks_->SetCreateFailureHandler([this] {
            error_ = "save";
            if (changed_) changed_();
        });
        if (!clocks_->Restore()) {
            error_ = "runtime";
            if (changed_) changed_();
            return true;
        }
        ReadError(clocks_->State());
    } catch (...) {
        error_ = "runtime";
        clocks_.reset();
        return false;
    }
    if (changed_) changed_();
    return true;
}

void TimeWidgetController::Shutdown() {
    if (clocks_) clocks_->Shutdown();
    clocks_.reset();
    instance_ = nullptr;
    preferencesPath_.clear();
    owner_ = {};
    changed_ = {};
    openSettings_ = {};
    resetGlassScope_ = {};
    error_.clear();
}
void TimeWidgetController::SetMembership(bool member, std::function<void()> requestMembership) {
    const bool changed = member_ != member;
    member_ = member;
    requestMembership_ = std::move(requestMembership);
    if (!clocks_) return;
    clocks_->ForEach([this](auto& session) { session.SetMembership(member_, requestMembership_); });
    if (changed) {
        ReadError(clocks_->State());
        if (changed_) changed_();
    }
}

bool TimeWidgetController::BlockedStyle(ui::PageCommand command) const {
    if (member_) return false;
    const auto action = ui::ClockActionForPage(command);
    if (!action || action->type != clock::ActionType::SelectStyle || !shell::MemberClockStyle(action->value)) return false;
    if (const auto request = requestMembership_) request();
    return true;
}

bool TimeWidgetController::NeedsWeather() const {
    bool needed=false;
    if(clocks_)clocks_->ForEach([&](auto& session){needed|=session.WeatherRequested();});
    return needed;
}
void TimeWidgetController::SetWeather(clock::Weather value) {
    weather_=std::move(value);
    if(clocks_)clocks_->ForEach([&](auto& session){session.SetWeather(weather_);});
}

SettingsSnapshot TimeWidgetController::Load(const std::string& path) const {
    return store_.Load(path);
}

bool TimeWidgetController::Save(const std::string& path, const SettingsSnapshot& snapshot) {
    if (path.empty() || !store_.Save(path, snapshot)) {
        error_ = "save";
        return false;
    }
    error_.clear();
    return true;
}

void TimeWidgetController::ReadError(std::wstring_view state) {
    error_.clear();
    constexpr std::wstring_view key = L"\"error\":\"";
    const auto at = state.find(key);
    if (at == std::wstring_view::npos) return;
    const auto start = at + key.size();
    const auto end = state.find(L'"', start);
    if (end == std::wstring_view::npos) return;
    for (auto index = start; index < end; ++index)
        error_.push_back(static_cast<char>(state[index]));
}

bool TimeWidgetController::Apply(lume::ui::PageCommand command) {
    if (!clocks_ || BlockedStyle(command)) return false;
    const auto result = clocks_->HandlePage(command);
    if (!result) {
        error_ = "rejected";
        return false;
    }
    ReadError(*result);
    if (changed_) changed_();
    return error_.empty();
}

bool TimeWidgetController::Add(lume::ui::PageCommand style) {
    if (!clocks_ || BlockedStyle(style)) return false;
    const bool ok = clocks_->Add([this, style](auto& session) {
        const auto reply = session.HandlePage(style, owner_ ? owner_() : nullptr);
        if (!reply) return false;
        ReadError(*reply);
        return error_.empty();
    });
    if (!ok && error_.empty()) error_ = "create";
    if (changed_) changed_();
    return ok;
}

bool TimeWidgetController::SelectInstance(int oneBasedIndex) {
    if (!clocks_ || oneBasedIndex < 1 ||
        static_cast<std::size_t>(oneBasedIndex) > clocks_->InstanceCount()) return false;
    const auto command = static_cast<lume::ui::PageCommand>(
        static_cast<int>(lume::ui::PageCommand::ClockInstanceFirst) + oneBasedIndex - 1);
    const auto result = clocks_->HandlePage(command);
    if (!result) return false;
    ReadError(*result);
    if (changed_) changed_();
    return error_.empty();
}

const ClockSettings& TimeWidgetController::Settings() const {
    static const ClockSettings defaults{};
    return clocks_ ? clocks_->Selected().Snapshot() : defaults;
}

bool TimeWidgetController::Running() const {
    return clocks_ && clocks_->Selected().Running();
}

std::size_t TimeWidgetController::InstanceCount() const {
    return clocks_ ? clocks_->InstanceCount() : 0;
}

std::size_t TimeWidgetController::SelectedInstance() const {
    return clocks_ ? clocks_->SelectedInstance() : 1;
}

uint32_t TimeWidgetController::SelectedGlassScope() const {
    return clocks_ ? clocks_->SelectedGlassScope() : lume::platform::windows::glass_scope::Clock;
}

}  // namespace lume::remake
