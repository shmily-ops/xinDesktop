#pragma once

#include "apps/shell/clock_session.h"
#include "apps/shell/widget_instances.h"
#include "core/settings/settings_store.h"
#include "core/settings/json_settings_codec.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include <functional>
#include <memory>
#include <string>

namespace lume::remake {

class TimeWidgetController final {
public:
    TimeWidgetController() = default;
    ~TimeWidgetController();
    TimeWidgetController(const TimeWidgetController&) = delete;
    TimeWidgetController& operator=(const TimeWidgetController&) = delete;

    bool Initialize(HINSTANCE instance, std::string preferencesPath,
        std::function<HWND()> owner, std::function<void()> changed,
        std::function<void()> openSettings, std::function<bool(uint32_t)> resetGlassScope = {});
    void Shutdown();
    void SetMembership(bool member, std::function<void()> requestMembership);
    bool BlockedStyle(ui::PageCommand command) const;
    bool Ready() const { return clocks_ != nullptr; }
    bool Apply(lume::ui::PageCommand command);
    bool Add(lume::ui::PageCommand style);
    bool SelectInstance(int oneBasedIndex);

    const lume::settings::ClockSettings& Settings() const;
    bool Running() const;
    std::size_t InstanceCount() const;
    std::size_t SelectedInstance() const;
    uint32_t SelectedGlassScope() const;
    bool NeedsWeather() const;
    void SetWeather(clock::Weather);
    const std::string& Error() const { return error_; }

private:
    lume::settings::SettingsSnapshot Load(const std::string& path) const;
    bool Save(const std::string& path, const lume::settings::SettingsSnapshot& snapshot);
    bool Start(HINSTANCE instance);
    void ReadError(std::wstring_view state);

    HINSTANCE instance_ = nullptr;
    std::string preferencesPath_;
    std::function<HWND()> owner_;
    std::function<void()> changed_;
    std::function<void()> openSettings_, requestMembership_;
    bool member_ = false;
    std::function<bool(uint32_t)> resetGlassScope_;
    lume::platform::windows::LocalSettingsFileStore files_;
    lume::settings::JsonSettingsCodec codec_;
    lume::settings::SettingsStore store_{files_, codec_};
    std::unique_ptr<lume::shell::WidgetInstances<lume::shell::ClockSession>> clocks_;
    std::string error_;
    clock::Weather weather_;
};

}  // namespace lume::remake
