#pragma once
#include "apps/settings-shell/widgets/desktop_widget_component.h"
#include "core/ui/page_bridge.h"
#include "core/dynamic_island/island_model.h"
#include "platform/windows/calendar/calendar_todo_view.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace lume::shell { class TodoSession; }
namespace lume::remake {
class MaterialSettings;

struct DesktopWidgetOptions {
    HINSTANCE instance = nullptr;
    HWND owner = nullptr;
    std::string directory, legacyDirectory;
    MaterialSettings* materials = nullptr;
    std::function<void(DesktopWidgetComponent)> changed, openSettings;
    std::function<bool(const std::string&, const std::string&)> remapDock;
    std::function<bool(const std::string&, bool launchpad)> addToDock;
    std::function<void(HWND,POINT)> openOrganizerIconSettings;
    bool automaticDesktop = true;
    std::function<void()> openLocation, requestLocation;
    std::wstring locationHint;
    UINT musicChangedMessage = 0;
    bool legacyUnavailable = false;
};

class DesktopWidgetController final {
public:
    DesktopWidgetController();
    ~DesktopWidgetController();
    DesktopWidgetController(const DesktopWidgetController&) = delete;
    DesktopWidgetController& operator=(const DesktopWidgetController&) = delete;

    bool Initialize(DesktopWidgetOptions options);
    void Shutdown();
    void SetMembership(bool member, std::function<void()> requestMembership);
    static bool MemberMusicStyle(ui::PageCommand command);
    bool BlockedMusicStyle(ui::PageCommand command) const;
    bool Prepare(DesktopWidgetComponent);
    bool Ready(DesktopWidgetComponent) const;
    bool Enabled(DesktopWidgetComponent) const;
    bool Running() const;
    bool Apply(DesktopWidgetComponent, ui::PageCommand);
    bool Toggle(DesktopWidgetComponent, bool);
    bool Add(DesktopWidgetComponent, ui::PageCommand style = ui::PageCommand::Ready);
    bool SetMusicMaterial(std::string);
    bool SetMusicScale(int);
    bool SelectMusicInstance(int oneBasedIndex);
    std::string WeatherCity() const;
    bool SetWeatherCity(ui::PageCommand);
    void SetWeatherHint(std::wstring);
    void SetIslandWeatherActive(bool);
    void SetClockWeatherActive(bool);
    dynamic_island::Weather IslandWeather() const;
    std::uint64_t IslandWeatherObservedAt() const;
    // The settings page borrows the shared UI-thread session until Shutdown.
    // Reading or editing tasks does not create or enable a desktop widget.
    platform::windows::CalendarTodoPort TodoPort();
    std::shared_ptr<shell::TodoSession> SharedTodos();
    bool OpenTask(calendar::Date day, const std::string& id = {}, int quadrant = todo::DefaultQuadrant,
                  std::optional<int> startMinute = {}, std::optional<RECT> trigger = {});
    // Capture selectedCollectionId and title from State(Organizer) when editing starts.
    bool RenameOrganizer(const std::string& collectionId, const std::string& originalTitle, std::wstring_view newTitle);
    uint32_t GlassScope(DesktopWidgetComponent) const;
    nlohmann::json State(DesktopWidgetComponent) const;
    bool RemapItemPaths(const std::string& from, const std::string& to);
    static constexpr UINT_PTR MusicTimer = 0x7463;
    void UpdateMusic();

private:
    struct Impl;
    bool member_ = false;
    std::function<void()> requestMembership_;
    std::unique_ptr<Impl> impl_;
};
}  // namespace lume::remake
