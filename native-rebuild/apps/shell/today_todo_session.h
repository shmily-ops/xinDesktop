#pragma once
#include "apps/shell/material_selection_request.h"
#include "core/settings/file_store.h"
#include "core/ui/page_bridge.h"
#include "core/widget/widget_preferences.h"
#include "platform/windows/calendar/calendar_todo_view.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
namespace lume::shell {
class TodayTodoSession final {
public:
    using Notify=std::function<void(const std::wstring&,bool)>;
    using OpenEditor=std::function<void(const std::string&,calendar::Date,HWND,std::optional<RECT>)>;

    TodayTodoSession(HINSTANCE,std::string path,Notify,std::function<void()> settings,
                   platform::windows::CalendarTodoPort todos,
                   settings::IFileStore* files=nullptr,
                   OpenEditor openTodoEditor={});
    ~TodayTodoSession();
    bool Restore();
    bool Add();
    void SetMaterialSelectionHandler(MaterialSelectionHandler);
    void SetGlassHandlers(std::function<void(uint32_t,uint32_t)> copy,std::function<void()> changed);
    uint32_t SelectedGlassScope()const;
    // Native menus and the settings page target the checklist they represent.
    std::optional<std::wstring> HandleMaterialSelection(ui::PageCommand, HWND source);
    std::optional<std::wstring> HandlePage(ui::PageCommand);
    // The settings page's 组件颜色: a colour picker over owner.
    std::wstring EditColor(HWND owner);
    std::wstring EditTextColor(HWND owner);
    std::wstring State()const;
    void Shutdown();
    bool Running()const;
    HWND Handle()const;
    const widget::Preferences& Snapshot()const;
    calendar::Date DisplayedDate()const;
    void Refresh();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
