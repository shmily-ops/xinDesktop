#include "apps/settings-shell/ui/navigation.h"
#include "apps/settings-shell/island/island_todos.h"
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "apps/settings-shell/widgets/desktop_widget_store.h"
#include "core/calendar/calendar_preferences_codec.h"
#include "core/spectrum/spectrum.h"
#include "core/organizer/desktop_organization.h"
#include "core/organizer/organizer_store.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/IceWidgetMenu.h"
#include "platform/windows/widget_ui/IceWidgetColorPicker.h"
#include "platform/windows/widget_ui/resource.h"

#include <objbase.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace {
using namespace lume::remake;
using Widget = DesktopWidgetComponent;
using C = lume::ui::PageCommand;
namespace fs = std::filesystem;
namespace layer = lume::platform::windows::window_layer;

void Check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

void CheckNavigation() {
    Navigation nav;
    nav.Filter(L"");
    Check(nav.Current() == Page::General, "start without an account");
    for (const auto page : {Page::Guide}) {
        Check(!nav.Visit(page) && nav.Current() == Page::General, "retired pages cannot be opened");
        for (const auto* item : nav.Visible()) Check(item->page != page, "retired sidebar entry");
    }
    // Restored personal-build page: double-click to hide desktop icons must be
    // reachable from both the sidebar and search, unlike the retired pages above.
    Check(nav.Visit(Page::DesktopIcons) && nav.Current() == Page::DesktopIcons,
        "desktop icon hiding page can be opened again");
    bool sidebarEntry = false;
    for (const auto* item : nav.Visible()) sidebarEntry |= item->page == Page::DesktopIcons;
    Check(sidebarEntry, "desktop icon hiding has a sidebar entry");
    nav.Filter(L"双击隐藏");
    Check(nav.Visible().size() == 1 && nav.Visible().front()->page == Page::DesktopIcons,
        "double-click hiding is searchable");
    nav.Filter(L"");
    Check(nav.Visit(Page::General) && !nav.CanGoForward(), "desktop icon page is independent");
    nav.Visit(Page::DesktopWidgets);
    for (const auto kind : {Widget::Time, Widget::Calendar, Widget::Weather, Widget::TodayTodo,
             Widget::Almanac, Widget::Performance, Widget::Music, Widget::Spectrum, Widget::Pomodoro,
             Widget::Moments, Widget::Countdown, Widget::Organizer}) {
        Check(nav.Visit(PageForWidget(kind)) && WidgetForPage(nav.Current()) == kind, "open widget details");
        Check(nav.Back() && nav.Current() == Page::DesktopWidgets && nav.Forward() &&
            WidgetForPage(nav.Current()) == kind && nav.Back(), "back and forward between catalog and widget");
    }
    Check(nav.Visit(Page::Performance) && !WidgetForPage(nav.Current()) && !nav.CanGoForward(),
        "application performance remains independent of the desktop widget");
    nav.Filter(L"时光");
    Check(nav.Visible().size() == 1 && nav.Visible().front()->page == Page::DesktopWidgets, "find Moments");
    for (const auto* query : {L"四象限", L"緊急", L"quadrants"}) {
        nav.Filter(query);
        Check(nav.Visible().size() == 1 && nav.Visible().front()->page == Page::Todos &&
            nav.Visit(nav.Visible().front()->page) && nav.Current() == Page::Todos &&
            !nav.CanGoBack() && !WidgetForPage(nav.Current()), "guests can open the task manager from search");
        Check(nav.Visit(Page::General) && !nav.CanGoForward(), "task manager is an independent sidebar page");
    }
    Check(nav.Visit(Page::Todos) && nav.Visit(Page::Wallpaper) && nav.Visit(Page::Todos),
        "guests can return to the task manager from wallpaper");
    nav.Visit(Page::General);
    nav.Visit(Page::Materials);
    nav.Back();
    for (const auto* query : {L"用户数据", L"壁纸目录", L"使用者資料", L"桌布目錄", L"Wallpaper Folder", L"user data"}) {
        nav.Filter(query);
        Check(nav.Visible().size() == 1 && nav.Visible().front()->page == Page::UserData &&
            nav.Visit(nav.Visible().front()->page) && nav.Back() && nav.Current() == Page::General &&
            nav.Forward() && nav.Current() == Page::UserData && nav.Back(),
            "directory searches lead directly to User Data under General");
    }
    for (const auto* query : {L"新手引导", L"鼠标美化", L"Software Update"}) {
        nav.Filter(query);
        Check(nav.Visible().empty() && nav.CanGoForward(), "retired search terms preserve history");
    }
}

void CheckOrganizerRename(DesktopWidgetOptions options, const fs::path& directory) {
    Check(fs::create_directory(directory), "isolate organizer rename preferences");
    options.directory = directory.u8string();
    options.automaticDesktop = false;
    const auto file = directory / "organizer-preferences.json";
    auto seed = lume::organizer::DesktopDefaults();
    seed.collections[0].iconScale = 70;
    seed.collections[0].items.push_back({"11111111-1111-4111-8111-111111111111", "C:\\Folder", "Folder",
                                         lume::organizer::ItemKind::Folder});
    std::string bytes;
    Check(lume::organizer::Encode(seed, bytes), "seed three tabs in a single organizer");
    std::ofstream(file) << bytes;
    DesktopWidgetController widgets;
    const auto state = [&] { return widgets.State(Widget::Organizer); };
    Check(widgets.Initialize(options) && !widgets.Enabled(Widget::Organizer) &&
          state().at("iconScale") == 100, "reset and disable the private organizer without losing its tabs");
    const auto stored = nlohmann::json::parse(std::ifstream(file));
    Check(stored["collections"][0]["items"][0]["path"] == "C:\\Folder" && stored["collections"][0]["bounds"].is_null(),
          "organizer keeps references and returns to automatic placement");
    Check(widgets.Toggle(Widget::Organizer, true) && state().at("instances") == 3 && state().at("iconScale") == 100,
          "manually enabling the organizer restores all its tabs at the new default size");
    const auto smaller = static_cast<C>(static_cast<int>(C::OrganizerIconScaleFirst) + 70 - 50);
    for (const auto reset : {C::OrganizerResetIcons, C::OrganizerResetIconAppearance}) {
        Check(widgets.Apply(Widget::Organizer, smaller) && state().at("iconScale") == 70 &&
              widgets.Apply(Widget::Organizer, reset) && state().at("iconScale") == 100,
              "both organizer icon reset actions return the current group to 100 percent");
    }
    const auto first = state();
    const auto secondTab = static_cast<C>(static_cast<int>(C::OrganizerInstanceFirst) + 1);
    Check(widgets.Apply(Widget::Organizer, secondTab), "switch tabs while editing the first title");
    const auto id = state().at("selectedCollectionId").get<std::string>();
    const auto original = state().at("title").get<std::string>();
    Check(id == seed.collections[1].id &&
        !widgets.RenameOrganizer(first.at("selectedCollectionId").get<std::string>(),
                                first.at("title").get<std::string>(), L"stale"), "reject the previous tab's editor");
    Check(!widgets.RenameOrganizer(id, original, L"　 ") &&
        !widgets.RenameOrganizer(id, original, std::wstring(81, L'x')) && state().at("title") == original,
        "reject blank or overlong titles without changing the tab");
    const auto blocked = directory / "organizer-preferences.json.tmp";
    Check(fs::create_directory(blocked) && !widgets.RenameOrganizer(id, original, L"not saved") &&
        state().at("title") == original && state().at("running") == true, "failed write rolls the live title back");
    fs::remove(blocked);
    Check(widgets.RenameOrganizer(id, original, L"  我的资料 📁  ") &&
        !widgets.RenameOrganizer(id, original, L"stale") && state().at("title") == u8"我的资料 📁" &&
        state().at("collections").at(0).at("title") == first.at("title"),
        "save the selected tab only and reject edits using an outdated title");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && state().at("selectedCollectionId") == id &&
        state().at("title") == u8"我的资料 📁", "restore the selected tab and its new title");
    widgets.Shutdown();
}

void CheckTodoPage(DesktopWidgetOptions options, const fs::path& directory) {
    options.directory = directory.u8string();
    options.legacyDirectory.clear();
    unsigned changes = 0;
    DesktopWidgetController widgets;
    IslandTodos island(widgets);
    options.changed = [&](Widget kind) {
        if (kind == Widget::TodayTodo) { ++changes; island.Changed(); }
    };
    const auto source = island.Source({});
    const auto noWidgets = [&] {
        return !widgets.Running() && !widgets.Ready(Widget::TodayTodo) && !widgets.Ready(Widget::Calendar) &&
            !fs::exists(directory / "today-todo-preferences.json") && !fs::exists(directory / "calendar-preferences.json");
    };
    Check(!widgets.TodoPort().read && widgets.Initialize(options) && noWidgets(), "start without desktop widgets");
    auto port = widgets.TodoPort();
    Check(port.time && port.now && port.read && port.dispatch && port.read().writable && port.read().tasks.empty(),
        "open a fresh local task repository without a calendar or checklist");
    const lume::calendar::Date day{2030, 5, 14}, other{2030, 5, 15};
    Check(source.writable() && !source.hasTodos(day) && source.forDay(day).empty(),
          "the island and task manager open the same empty calendar");
    Check(!widgets.OpenTask({2030, 2, 30}) && !widgets.OpenTask(day, {}, 5) && !widgets.OpenTask(day, "missing"),
        "ignore unavailable tasks and invalid creation targets");

    const auto finish = [&](const wchar_t* title, int action) {
        const auto sheet = FindWindowW(L"LumeTodoSheetWindow", nullptr);
        Check(sheet && GetWindow(sheet, GW_OWNER) == options.owner && !IsWindowEnabled(options.owner),
            "task editor belongs to the settings window");
        if (title) {
            HWND field = nullptr;
            EnumChildWindows(sheet, [](HWND child, LPARAM data) -> BOOL {
                if (GetDlgCtrlID(child) != 101) return TRUE;
                *reinterpret_cast<HWND*>(data) = child;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&field));
            Check(field && SetWindowTextW(field, title), "edit task title");
        }
        const auto button = GetDlgItem(sheet, action);
        Check(button && IsWindowEnabled(button), "task action is available");
        SendMessageW(button, BM_CLICK, 0, 0);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Check(!IsWindow(sheet) && IsWindowEnabled(options.owner), "task editor returns control to settings");
    };
    constexpr int save = 106, cancel = 107, erase = 123;
    Check(widgets.OpenTask(day, {}, 2) && !widgets.OpenTask(other), "open one editor for the selected day and quadrant");
    finish(L"安排会议", save);
    auto snapshot = port.read();
    Check(changes == 1 && snapshot.tasks.size() == 1 && snapshot.tasks.front().day == day &&
        snapshot.tasks.front().quadrant == 2 && snapshot.tasks.front().title == u8"安排会议" && noWidgets(),
        "the shared task page receives a change and keeps the selected day and quadrant");
    const auto id = snapshot.tasks.front().id;
    Check(source.hasTodos(day) && !source.hasTodos(other) && source.forDay(day).size() == 1 &&
          source.forDay(day).at(0).id == id && source.find(id) && source.find(id)->title == L"安排会议",
          "a task manager edit invalidates the island day cache");
    Check(widgets.OpenTask(other, id), "edit a task by id from another date");
    finish(L"取消这次编辑", cancel);
    Check(changes == 1 && port.read().tasks.at(0).title == u8"安排会议", "cancel discards the draft");
    Check(widgets.OpenTask(other, id), "reopen the stored task");
    finish(L"安排例会", save);
    const auto row = source.find(id);
    Check(row && row->title == L"安排例会" && !row->completed, "island sees updated title");
    source.toggle(*row);
    Check(port.read().tasks.front().completed && changes == 3 && noWidgets(),
          "checking off the island task refreshes the manager without enabling a widget");
    island.Detach();
    widgets.Shutdown();
    Check(!widgets.TodoPort().read && widgets.Initialize(options), "restart the shared task session");
    port = widgets.TodoPort();
    snapshot = port.read();
    Check(snapshot.tasks.size() == 1 && snapshot.tasks.front().id == id && snapshot.tasks.front().completed &&
        snapshot.tasks.front().title == u8"安排例会" && snapshot.tasks.front().day == day &&
        snapshot.tasks.front().quadrant == 2, "a title edit preserves the original date and quadrant across restart");
    Check(source.hasTodos(day) && source.find(id) && source.find(id)->completed, "reconnect the island after restart");
    source.openTask(id);
    finish(nullptr, erase);
    Check(!widgets.OpenTask(day, id) && noWidgets() && !source.hasTodos(day) && !source.find(id),
          "deleting a task clears both views without desktop widgets");
    island.Detach();
    widgets.Shutdown();

    const auto data = directory / "todo-data" / "local" / "todo-data.json";
    std::ofstream(data) << R"({"version":999,"tasks":[]})";
    Check(widgets.Initialize(options) && !widgets.TodoPort().read().writable && !source.writable() && !widgets.OpenTask(day) &&
        nlohmann::json::parse(std::ifstream(data)).at("version") == 999, "protect newer task files from edits");
    widgets.Shutdown();
}

void CheckPanelColor(DesktopWidgetOptions options, const fs::path& directory, Widget kind) {
    options.directory = directory.u8string();
    options.legacyDirectory.clear();
    DesktopWidgetController widgets;
    const bool calendar = kind == Widget::Calendar;
    const auto solid = calendar ? C::CalendarSolid : C::TodayTodoSolid;
    const auto none = calendar ? C::CalendarMaterialNone : C::TodayTodoMaterialNone;
    const auto frosted = calendar ? C::CalendarFrostedGlass : C::TodayTodoFrostedGlass;
    const auto color = calendar ? C::CalendarPanelColor : C::TodayTodoColor;
    const auto settings = [&] {
        auto state = widgets.State(kind);
        return calendar ? state.at("calendar") : state;
    };
    const auto key = calendar ? "panelColor" : "color";
    Check(widgets.Initialize(options) && widgets.Toggle(kind, true), "open the private calendar or checklist");
    const HWND widget = calendar ? FindWindowW(L"LumeNativeDesktopCalendar", L"Lume Calendar") :
        FindWindowW(L"LumeNativeDesktopWidget", L"Lume 今日待办");
    Check(widget != nullptr, "find the widget for background selection");
    static thread_local std::optional<unsigned> swatch;
    static thread_local HWND pickerOwner;
    static thread_local IceWidgetColor input;
    static thread_local bool accept, menuShown;
    IceWidgetMenu::SetWidgetPresenter([](HWND, POINT, const std::vector<IceWidgetMenu::Entry>& entries)
        -> std::optional<UINT> {
        menuShown = true;
        for (const auto& entry : entries) {
            if (entry.command != IceWidgetMenu::PanelColorCommand) continue;
            Check(entry.label == L"背景基础色" && entry.enabled && entry.color, "background command and swatch");
            swatch = entry.color;
            return entry.command;
        }
        return 0u;
    });
    IceWidgetColorPicker::SetPresenter([](HWND owner, IceWidgetColor& value, COLORREF) -> std::optional<bool> {
        pickerOwner = owner;
        input = value;
        value = {0x28, 0xb2, 0x9c, 123};
        return accept;
    });
    const auto choose = [&](bool save) {
        swatch.reset();
        pickerOwner = nullptr;
        menuShown = false;
        accept = save;
        SendMessageW(widget, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(widget), MAKELPARAM(100, 100));
        Check(menuShown, "widget presents the material menu");
    };
    choose(false);
    Check(!swatch && !pickerOwner, "liquid glass hides the background command");
    Check(widgets.Apply(kind, solid), "select solid material");
    choose(false);
    Check(swatch == 0x2c2c2eu && pickerOwner == widget && settings().at(key) == "#2c2c2e",
        "cancel preserves the solid background");
    choose(true);
    const auto expected = calendar ? "#28b29c7b" : "#28b29c";
    Check(settings().at(key) == expected && settings().at("material") == "solid", "save the solid background");
    if (calendar) Check(settings().at("textColor") == "#ffffff" && settings().at("highlightColor") == "#0a84ff",
        "the background is independent of calendar text and accent");
    for (const auto material : {none, frosted}) {
        Check(widgets.Apply(kind, material), "change material after saving a background");
        choose(false);
        Check(!swatch && !pickerOwner && settings().at(key) == expected, "hide the command and preserve the color");
    }
    Check(widgets.Apply(kind, solid), "restore solid material");
    choose(false);
    Check(swatch == 0x28b29cu && pickerOwner == widget, "restore the saved background swatch");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && settings().at(key) == expected && widgets.Apply(kind, color) &&
        pickerOwner == options.owner && input.red == 0x28 && input.green == 0xb2 && input.blue == 0x9c &&
        input.alpha == (calendar ? 123 : 255), "the settings picker receives the saved background after restart");
    IceWidgetColorPicker::SetPresenter(nullptr);
    IceWidgetMenu::SetWidgetPresenter(nullptr);
    widgets.Shutdown();
}

void CheckPerformanceColor(DesktopWidgetOptions options, const fs::path& directory) {
    options.directory = directory.u8string();
    options.legacyDirectory.clear();
    DesktopWidgetController widgets;
    constexpr auto kind = Widget::Performance;
    Check(widgets.Initialize(options) && widgets.Toggle(kind, true), "open the private performance widget");
    const auto widget = FindWindowW(L"LumeNativeDesktopWidget", L"Lume 性能");
    Check(widget != nullptr, "find performance window");
    static thread_local std::optional<unsigned> swatch;
    static thread_local IceWidgetColor input;
    static thread_local HWND pickerOwner;
    static thread_local bool accept, menuShown;
    IceWidgetMenu::SetWidgetPresenter([](HWND, POINT, const std::vector<IceWidgetMenu::Entry>& entries)
        -> std::optional<UINT> {
        menuShown = true;
        for (const auto& entry : entries) {
            if (entry.command != IDM_LUME_WIDGET_COLOR || !entry.enabled) continue;
            swatch = entry.color;
            return entry.command;
        }
        return 0u;
    });
    IceWidgetColorPicker::SetPresenter([](HWND owner, IceWidgetColor& color, COLORREF) -> std::optional<bool> {
        pickerOwner = owner;
        input = color;
        color = {0x28, 0xb2, 0x9c, 123};
        return accept;
    });
    const auto choose = [&] (bool save) {
        swatch.reset();
        pickerOwner = nullptr;
        menuShown = false;
        accept = save;
        SendMessageW(widget, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(widget), MAKELPARAM(100, 100));
        Check(menuShown, "performance window presents its context menu");
    };
    choose(false);
    Check(!swatch && !pickerOwner, "the multicolor style has no base color command");
    Check(widgets.Apply(kind, C::PerformanceStyle2), "select the gauge style");
    choose(false);
    Check(swatch == 0xffffffu && pickerOwner == widget && widgets.State(kind).at("color") == "#ffffff",
        "cancel the second style's color picker without applying a change");
    choose(true);
    Check(widgets.State(kind).at("color") == "#28b29c", "apply the second style's base color");
    Check(widgets.Apply(kind, C::PerformanceStyle3), "select the concentric rings style");
    choose(false);
    Check(swatch == 0x28b29cu && pickerOwner == widget && input.alpha == 123,
        "the third style's color swatch and picker use the saved color and opacity");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && widgets.State(kind).at("style") == "3" &&
        widgets.State(kind).at("color") == "#28b29c", "restore the performance color after restart");
    Check(widgets.Apply(kind, C::PerformanceColor) && pickerOwner == options.owner && input.alpha == 123 &&
        input.red == 0x28 && input.green == 0xb2 && input.blue == 0x9c, "settings receives the restored color and alpha");
    IceWidgetColorPicker::SetPresenter(nullptr);
    IceWidgetMenu::SetWidgetPresenter(nullptr);
    widgets.Shutdown();
}

void CheckUpgrade(DesktopWidgetOptions options, const fs::path& root) {
    using Json = nlohmann::json;
    const auto legacy = root / "old-widgets", current = root / "changed-widgets";
    fs::create_directories(legacy / "todo-data/local");
    const Json old{{"version",2},{"enabled",true},{"material","solid"},{"locked",true},
                   {"x",240},{"y",42},{"width",580},{"height",320},{"placed",true}};
    const auto write = [](const fs::path& file, const std::string& bytes) {
        Check(static_cast<bool>(std::ofstream(file, std::ios::binary) << bytes), "write isolated profile");
    };
    const auto read = [](const fs::path& file) {
        std::ifstream stream(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto json = [&](const char* file) { return Json::parse(read(current / file)); };
    for (const auto name : {"music-widget.json", "today-todo-preferences.json", "today-todo-preferences.json.instance-31.json",
                            "moments-preferences.json.instance-15.json", "performance-preferences.json",
                            "almanac-preferences.json.bak", "pomodoro-preferences.json", "countdown-preferences.json"})
        write(legacy / name, old.dump());
    write(legacy / "today-todo-preferences.json.paused", "3\n");
    write(legacy / "todo-data/local/todo-data.json", "private task bytes");
    write(legacy / "weather-preferences.json", Json{{"city","beijing"},{"style",4},{"window",old}}.dump());
    write(legacy / "moments-preferences.json.instance-15.json.media", R"({"items":["x.jpg"],"style":2,"interval":21})");
    write(legacy / "pomodoro-preferences.json.timer", R"({"style":3,"day":123,"completed":8,"focus":45})");
    write(legacy / "countdown-preferences.json.event", R"({"style":2,"title":"生日","yearly":true,"date":12345})");
    write(legacy / "performance-preferences.json.look", R"({"style":3,"color":100})");
    lume::calendar::Preferences calendar;
    calendar.enabled = calendar.locked = true;
    calendar.theme = lume::calendar::Theme::Grid;
    calendar.Active()->width = calendar.Active()->height = 220;
    std::string encoded;
    Check(lume::calendar::CalendarPreferencesCodec{}.Encode(calendar, encoded), "encode calendar");
    write(legacy / "calendar-preferences.json", encoded);
    lume::spectrum::Preferences spectrum;
    spectrum.window.enabled = true;
    spectrum.window.width = 560;
    spectrum.style = lume::spectrum::Style::Waves;
    Check(lume::spectrum::EncodePreferences(spectrum, encoded), "encode spectrum");
    write(legacy / "spectrum-preferences.json", encoded);

    const auto fresh = root / "clean-widgets";
    Check(InitializeWidgetStore(fresh, legacy) &&
          read(fresh / "todo-data/local/todo-data.json") == "private task bytes", "only personal tasks move");
    for (const auto& entry : fs::directory_iterator(legacy))
        if (entry.is_regular_file())
            Check(!fs::exists(fresh / entry.path().filename()), "never import legacy widget preferences or sidecars");

    // A preview already used this directory before the one-time appearance
    // migration. Its own data stays local; the old application's does not cross.
    fs::create_directories(current);
    for (const auto& entry : fs::directory_iterator(legacy))
        if (entry.is_regular_file()) fs::copy_file(entry.path(), current / entry.path().filename());
    Check(InitializeWidgetStore(current, legacy), "reset the existing preview profile once");
    for (const auto name : {"music-widget.json", "today-todo-preferences.json", "today-todo-preferences.json.instance-31.json",
                            "moments-preferences.json.instance-15.json", "performance-preferences.json",
                            "almanac-preferences.json", "almanac-preferences.json.bak", "pomodoro-preferences.json", "countdown-preferences.json"}) {
        const auto value = json(name);
        Check(!value.at("enabled").get<bool>() && !value.at("locked").get<bool>() && !value.at("placed").get<bool>() &&
              value.at("width") == 400 && value.at("height") == 190 && value.at("material") == "frosted-glass",
              "all desktop window preferences start disabled at the default scale");
    }
    Check(json("weather-preferences.json")["city"] == "beijing" && json("weather-preferences.json")["style"] == 1 &&
          json("weather-preferences.json")["window"]["enabled"] == false &&
          json("weather-preferences.json")["window"]["material"] == "frosted-glass" &&
          json("spectrum-preferences.json")["window"]["material"] == "frosted-glass" &&
          json("spectrum-preferences.json")["window"]["width"] == 400 && json("spectrum-preferences.json")["window"]["enabled"] == false,
          "nested window defaults retain the user's city");
    auto bareSpectrum = json("spectrum-preferences.json");
    bareSpectrum.erase("version");
    Check(lume::spectrum::DecodePreferences(bareSpectrum.dump(), spectrum) &&
        spectrum.window.transparent && !spectrum.window.frosted, "pre-material spectrum retains its transparent appearance");
    {
        // 样式四（薄纱丝带）沿用 样式三 的 JSON 形态，无需新增字段。
        lume::spectrum::Preferences ribbon;
        ribbon.style = lume::spectrum::Style::Ribbon;
        lume::spectrum::Preferences decoded;
        Check(lume::spectrum::EncodePreferences(ribbon, encoded) && lume::spectrum::DecodePreferences(encoded, decoded) &&
              decoded.style == lume::spectrum::Style::Ribbon &&
              std::string(lume::spectrum::StyleName(decoded.style)) == "ribbon", "ribbon style round-trips");
    }
    Check(json("calendar-preferences.json")["profiles"]["grid"]["width"] == 190 &&
          json("calendar-preferences.json")["theme"] == "spacious" && json("calendar-preferences.json")["enabled"] == false,
          "calendar resets all profile dimensions");
    Check(read(current / "today-todo-preferences.json.paused") == "0\n3\n31\n" &&
          read(current / "moments-preferences.json.paused") == "15\n" &&
          read(current / "todo-data/local/todo-data.json") == "private task bytes", "preserve lists and resume data");
    Check(json("performance-preferences.json.look")["style"] == 1 &&
          json("moments-preferences.json.instance-15.json.media")["items"][0] == "x.jpg" &&
          json("pomodoro-preferences.json.timer")["completed"] == 8 && json("pomodoro-preferences.json.timer")["focus"] == 45 &&
          json("countdown-preferences.json.event")["title"] == "生日" && json("countdown-preferences.json.event")["date"] == 12345,
          "reset appearance without erasing content or timer history");
    Check(read(current / "desktop-defaults-120-v1/music-widget.json") == old.dump() &&
          read(legacy / "music-widget.json") == old.dump(), "original bytes archived and legacy profile left intact");
    write(current / "music-widget.json", old.dump());
    Check(InitializeWidgetStore(current, legacy) && json("music-widget.json") == old, "never reset later customizations");

    const auto retry = root / "retry-widgets";
    fs::create_directories(retry / "desktop-defaults-120-v1/pending");
    write(retry / "music-widget.json", old.dump());
    Check(!InitializeWidgetStore(retry, {}) && read(retry / "music-widget.json") == old.dump() &&
          !fs::exists(retry / "desktop-defaults-120-v1/complete"), "a failed backup leaves the source and no marker");
    fs::remove(retry / "desktop-defaults-120-v1/pending");
    Check(InitializeWidgetStore(retry, {}) && Json::parse(read(retry / "music-widget.json"))["enabled"] == false,
          "an interrupted migration retries on the next launch");

    const auto mixed = root / "mixed-widgets";
    fs::create_directories(mixed);
    options.directory = mixed.u8string();
    options.legacyDirectory.clear();
    const auto future = R"({"version":999,"enabled":true,"title":"future data"})";
    const auto tooLarge = std::string(8193, ' ');
    const auto largeMedia = std::string(256 * 1024 + 1, ' ');
    write(mixed / "calendar-preferences.json", future);
    write(mixed / "calendar-preferences.json.bak", read(legacy / "calendar-preferences.json"));
    write(mixed / "countdown-preferences.json", old.dump());
    write(mixed / "countdown-preferences.json.event", future);
    write(mixed / "moments-preferences.json.media", largeMedia);
    write(mixed / "performance-preferences.json.look", std::string(4097, ' '));
    write(mixed / "today-todo-preferences.json", tooLarge);
    write(mixed / "today-todo-preferences.json.bak", old.dump());
    write(mixed / "music-widget.json", old.dump());
    write(mixed / "music-widget.json.bak", tooLarge);
    DesktopWidgetController widgets;
    Check(widgets.Initialize(options) && !widgets.Running() && widgets.Ready(Widget::Music) &&
          !widgets.Enabled(Widget::Music) && widgets.State(Widget::Music).at("width") == 400 &&
          widgets.SetMusicScale(110), "unsupported groups leave other widgets usable");
    for (const auto kind : {Widget::Calendar, Widget::Countdown, Widget::Moments, Widget::TodayTodo, Widget::Performance})
        Check(!widgets.Ready(kind) && !widgets.Prepare(kind), "do not invoke destructive session recovery");
    widgets.Shutdown();
    Check(read(mixed / "calendar-preferences.json") == future &&
          read(mixed / "calendar-preferences.json.bak") == read(legacy / "calendar-preferences.json") &&
          !fs::exists(mixed / "calendar-preferences.json.corrupt") &&
          read(mixed / "today-todo-preferences.json") == tooLarge &&
          read(mixed / "today-todo-preferences.json.bak") == old.dump() &&
          read(mixed / "countdown-preferences.json") == old.dump() &&
          read(mixed / "countdown-preferences.json.event") == future &&
          read(mixed / "moments-preferences.json.media") == largeMedia,
          "leave unknown and oversized profiles intact, even with an older usable backup");
    write(mixed / "calendar-preferences.json", read(legacy / "calendar-preferences.json"));
    Check(widgets.Initialize(options) && widgets.Ready(Widget::Calendar) && !widgets.Enabled(Widget::Calendar) &&
          !widgets.Ready(Widget::Countdown) && widgets.State(Widget::Music).at("width") == 440 &&
          read(mixed / "desktop-defaults-120-v1/music-widget.json") == old.dump(),
          "retry repaired groups only, preserving later choices and the original archive");
    widgets.Shutdown();
}

void CheckDelayedUpgrade(DesktopWidgetOptions options, const fs::path& root) {
    const auto legacy = root / "data", current = root / "Widgets";
    const auto tasks = fs::path("todo-data/local");
    const auto boxes = fs::path("organizer-preferences.json");
    const auto database = tasks / "todo-data.json";
    const auto read = [](const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    options.directory = current.u8string();
    options.legacyDirectory = legacy.u8string();
    options.legacyUnavailable = true;
    DesktopWidgetController widgets;
    Check(widgets.Initialize(options) && !widgets.SharedTodos() && !widgets.TodoPort().read().writable &&
          !widgets.Prepare(Widget::Organizer) && widgets.Prepare(Widget::Music) && widgets.SetMusicScale(110),
          "an offline source protects only the two imported groups");
    widgets.Shutdown();
    Check(fs::exists(current / "desktop-defaults-120-v1/complete") && !fs::exists(current / database),
          "a completed preview can still receive missing groups");
    fs::create_directories(current / tasks);
    fs::create_directories(legacy / tasks);
    auto data = lume::organizer::DesktopDefaults();
    data.collections[0].enabled = true;
    data.collections[0].active = data.collections[1].id;
    data.collections[0].glassSlot = 3;
    data.collections[1].title = u8"项目资料";
    data.collections[1].iconScale = 80;
    data.collections[1].frosted = false;
    data.collections[1].items.push_back({"11111111-1111-4111-8111-111111111111", "C:\\Folder", "Folder",
                                        lume::organizer::ItemKind::Folder});
    std::string original;
    Check(lume::organizer::Encode(data, original), "encode a grouped legacy organizer");
    std::ofstream(legacy / boxes) << original;
    std::ofstream(legacy / database) << R"({"version":1,"tasks":[],"revision":47})";
    std::ofstream(legacy / tasks / "todo-outbox.json") << R"({"operations":[{"id":"pending"}]})";
    std::ofstream(legacy / tasks / "reminder-ledger.json.bak") << "reminder backup";
    options.legacyUnavailable = false;
    const auto lock = CreateFileW((legacy / database).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE, "hold original task database open");
    const bool started = widgets.Initialize(options);
    CloseHandle(lock);
    Check(started && !widgets.SharedTodos() && !widgets.TodoPort().read().writable &&
          !fs::exists(current / database) && !fs::exists(current / tasks / "todo-outbox.json") &&
          widgets.Ready(Widget::Organizer) && !widgets.Enabled(Widget::Organizer),
          "a failed task read exposes no partial generation and does not prevent organizer recovery");
    const auto saved = nlohmann::json::parse(read(current / boxes));
    const auto& tab = saved["collections"].at(1);
    Check(tab["title"] == u8"项目资料" && tab["parent"] == data.collections[0].id &&
          tab["items"][0]["path"] == "C:\\Folder" && tab["iconScale"] == 100 && tab["frosted"] == true &&
          saved["collections"][0]["bounds"].is_null() && !saved["collections"][0].contains("active") &&
          !saved["collections"][0].contains("glassSlot") && read(legacy / boxes) == original &&
          widgets.State(Widget::Music).at("width") == 440,
          "late import keeps tabs and references, resets only organizer appearance and leaves source intact");
    Check(widgets.Apply(Widget::Organizer, C::OrganizerShowNamesOff), "customize the migrated group");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && widgets.TodoPort().read().revision == 47 &&
          widgets.TodoPort().read().outboxCount == 1 && widgets.TodoPort().read().writable &&
          read(current / tasks / "reminder-ledger.json.bak") == "reminder backup" &&
          widgets.State(Widget::Organizer).at("showNames") == false, "retry tasks only, including the old outbox");
    widgets.Shutdown();
    std::ofstream(current / database) << R"({"version":1,"tasks":[],"revision":51,"outbox":[]})";
    options.legacyUnavailable = true;
    Check(widgets.Initialize(options) && widgets.TodoPort().read().revision == 51 &&
          widgets.TodoPort().read().writable && widgets.Ready(Widget::Organizer),
          "an offline legacy drive cannot disable an already migrated profile");
    widgets.Shutdown();
    fs::remove(current / boxes);
    Check(InitializeWidgetStore(current, legacy) && !fs::exists(current / boxes),
          "deleting imported organizer content must not resurrect old files");

    const auto existing = root / "previous-preview";
    fs::create_directories(existing / tasks);
    std::ofstream(existing / database) << R"({"version":1,"tasks":[],"revision":99})";
    std::ofstream(legacy / boxes) << R"({"version":999})";
    options.directory = existing.u8string();
    options.legacyUnavailable = false;
    Check(widgets.Initialize(options) && !widgets.Prepare(Widget::Organizer) &&
          widgets.TodoPort().read().revision == 99 && !fs::exists(existing / tasks / "todo-outbox.json"),
          "a preexisting new database wins as a whole despite an unsupported organizer");
    widgets.Shutdown();
    std::ofstream(legacy / boxes) << original;
    Check(InitializeWidgetStore(existing, legacy) && fs::exists(existing / boxes), "retry the repaired organizer");

    const auto preview = root / "ledger-preview", delayed = root / "ledger-source";
    fs::create_directories(preview / tasks);
    fs::create_directories(delayed / tasks);
    const auto ledger = tasks / "reminder-ledger.json";
    std::ofstream(preview / ledger) << "preview ledger";
    std::ofstream(delayed / ledger) << "old ledger";
    const auto blank = root / "ledger-blank";
    Check(InitializeWidgetStore(blank, delayed) && !fs::exists(blank / "legacy-todos-120.done") &&
          !fs::exists(blank / ledger) && InitializeWidgetStore(preview, delayed) &&
          !fs::exists(preview / "legacy-todos-120.done") &&
          read(preview / ledger) == "preview ledger", "reminders alone cannot finish a task migration");
    fs::copy_file(legacy / database, delayed / database);
    Check(InitializeWidgetStore(preview, delayed) && read(preview / database) == read(legacy / database) &&
          read(preview / ledger) == "preview ledger" && read(delayed / ledger) == "old ledger",
          "import a late task database without replacing either reminder history");

    const auto damaged = root / "damaged", protectedStore = root / "protected";
    fs::create_directories(damaged / tasks);
    std::ofstream(damaged / tasks / "todo-data.json.corrupt.2") << "isolated bytes";
    options.directory = protectedStore.u8string();
    options.legacyDirectory = damaged.u8string();
    Check(widgets.Initialize(options) && !widgets.TodoPort().read().writable &&
          read(protectedStore / tasks / "todo-data.json.corrupt.2") == "isolated bytes" &&
          !fs::exists(protectedStore / database), "an isolated task database stays read-only after upgrade");
    widgets.Shutdown();
    options.directory = damaged.u8string();
    options.legacyDirectory = legacy.u8string();
    Check(widgets.Initialize(options) && !widgets.TodoPort().read().writable &&
          !fs::exists(damaged / database) && read(damaged / tasks / "todo-data.json.corrupt.2") == "isolated bytes",
          "an already quarantined preview must not be overwritten or treated as a clean profile");
    widgets.Shutdown();
}

void Scenario(DesktopWidgetOptions options, const fs::path& root, const fs::path& cover) {
    CheckUpgrade(options, root);
    CheckDelayedUpgrade(options, root / "late");
    const auto old = root / "legacy", current = root / "widgets";
    Check(fs::create_directories(old), "create isolated profile");
    const auto second = root / L"照片.jpg";
    fs::copy_file(cover, second);
    const auto list = old / "moments-preferences.json.media";
    const nlohmann::json original{{"version", 1}, {"items", {cover.u8string(), second.u8string()}},
        {"interval", 10}, {"shuffle", false}, {"style", 1}};
    std::ofstream(list) << original.dump();
    std::ofstream(old / "unrelated.json") << "{}";

    options.directory = current.u8string();
    options.legacyDirectory = old.u8string();
    DesktopWidgetController widgets;
    Check(widgets.Initialize(options) && !widgets.Running() && !widgets.Ready(Widget::Weather),
        "import does not start other widgets");
    Check(!fs::exists(current / list.filename()) && !fs::exists(current / "unrelated.json"),
        "do not import the original photo list or unrelated files");
    widgets.Shutdown();
    std::ofstream(current / list.filename()) << original.dump();
    Check(widgets.Initialize(options) && widgets.State(Widget::Moments).at("items").size() == 2,
        "restore a photo list created in the new shell");
    for (const auto kind : {Widget::Calendar, Widget::Weather, Widget::TodayTodo, Widget::Almanac,
             Widget::Performance, Widget::Music, Widget::Spectrum, Widget::Pomodoro, Widget::Countdown,
             Widget::Moments, Widget::Organizer}) {
        Check(widgets.Prepare(kind), "prepare a fresh desktop widget");
        const auto state = widgets.State(kind);
        const auto material = kind == Widget::Calendar ? state.at("calendar").at("material") : state.at("material");
        if (material != "frosted-glass" || widgets.Enabled(kind))
            std::cerr << "widget " << static_cast<int>(kind) << " material: " << material
                      << " enabled: " << widgets.Enabled(kind) << '\n';
        Check(material == "frosted-glass" && !widgets.Enabled(kind), "fresh desktop widgets use frosted glass");
    }

    // Exercise settings while disabled. No weather queries, system media, audio capture
    // or desktop collection are needed to check persistence.
    Check(widgets.Apply(Widget::Calendar, C::CalendarGrid), "calendar style");
    Check(widgets.Apply(Widget::Weather, C::WeatherCityBeijing), "weather city");
    Check(widgets.Apply(Widget::TodayTodo, C::TodayTodoSolid), "checklist material");
    Check(widgets.Apply(Widget::Almanac, C::AlmanacMaterialNone), "almanac material");
    Check(widgets.Apply(Widget::Performance, C::PerformanceStyle3), "performance style");
    Check(widgets.SetMusicScale(110), "music size");
    Check(widgets.Apply(Widget::Spectrum, C::SpectrumStyleWaves), "spectrum style");
    Check(widgets.Apply(Widget::Spectrum, C::SpectrumMaterialNone), "choose a bare spectrum");
    Check(widgets.Apply(Widget::Pomodoro, C::PomodoroStyleLast), "pomodoro style");
    Check(widgets.Apply(Widget::Countdown, C::CountdownStyleLast), "countdown style");
    Check(widgets.Apply(Widget::Organizer, C::OrganizerShowNamesOff), "organizer labels");
    const auto organizer = widgets.State(Widget::Organizer);
    Check(organizer.at("iconScale") == 100 && !widgets.Enabled(Widget::Organizer),
          "a fresh organizer also starts disabled with full-size icons");
    Check(widgets.RenameOrganizer(organizer.at("selectedCollectionId").get<std::string>(),
        organizer.at("title").get<std::string>(), L"文件夹"), "edit a title without a desktop window");
    Check(!widgets.Running(), "settings must not activate any widget");

    const auto window = [] { return FindWindowW(L"LumeNativeDesktopWidget", nullptr); };
    Check(widgets.Toggle(Widget::Moments, true) && widgets.Enabled(Widget::Moments) &&
        IsWindowVisible(window()), "show the local photo widget");
    Check(widgets.Apply(Widget::Moments, C::MomentsStyleLast) &&
        widgets.Apply(Widget::Moments, C::MomentsIntervalFirst) &&
        widgets.Apply(Widget::Moments, C::MomentsShuffleOn), "change photo playback");
    widgets.Shutdown();
    Check(!window(), "release photo window at shutdown");

    Check(widgets.Initialize(options) && widgets.Enabled(Widget::Moments) && IsWindowVisible(window()),
        "restore photo window");
    const auto moments = widgets.State(Widget::Moments);
    Check(moments.at("style") == "2" && moments.at("interval") == 3 && moments.at("shuffle") == true &&
        moments.at("items").size() == 2, "restore moments appearance, interval and list");
    Check(widgets.State(Widget::Calendar).at("calendar").at("theme") == "grid", "restore calendar");
    Check(widgets.State(Widget::Weather).at("city") == "beijing", "restore weather");
    Check(widgets.State(Widget::TodayTodo).at("material") == "solid", "restore checklist");
    Check(widgets.State(Widget::Almanac).at("material") == "none", "restore almanac");
    Check(widgets.State(Widget::Performance).at("style") == "3", "restore performance");
    Check(widgets.State(Widget::Music).at("width") == 440, "restore music size");
    Check(widgets.State(Widget::Spectrum).at("style") == "waves" &&
        widgets.State(Widget::Spectrum).at("material") == "none", "restore the spectrum style and explicit material");
    Check(widgets.State(Widget::Pomodoro).at("style") == "2", "restore pomodoro");
    Check(widgets.State(Widget::Countdown).at("style") == "3", "restore countdown");
    Check(widgets.State(Widget::Organizer).at("showNames") == false &&
        widgets.State(Widget::Organizer).at("title") == u8"文件夹", "restore organizer appearance and title");

    Check(!widgets.Apply(Widget::Weather, C::WeatherStyle4) &&
        widgets.Apply(Widget::Weather, C::WeatherStyle3) &&
        widgets.Apply(Widget::Pomodoro, C::PomodoroFocusFirst) &&
        widgets.Apply(Widget::Countdown, C::CountdownCountUpOn), "customize independent settings");
    const auto event = widgets.State(Widget::Countdown);
    for (auto kind : {Widget::Weather, Widget::TodayTodo, Widget::Almanac, Widget::Performance,
             Widget::Music, Widget::Spectrum, Widget::Pomodoro, Widget::Countdown, Widget::Moments})
        Check(widgets.Apply(kind, C::WidgetResetAppearance), "apply selected widget appearance defaults");
    const auto photos = widgets.State(Widget::Moments);
    Check(photos.at("style") == "1" && photos.at("interval") == 3 && photos.at("shuffle") == true &&
        photos.at("items") == moments.at("items") && IsWindowVisible(window()), "appearance preserves slideshow");
    Check(widgets.State(Widget::Pomodoro).at("focus") == 1 && widgets.State(Widget::Countdown).at("mode") == "up",
        "appearance preserves duration and counting");
    Check(widgets.Apply(Widget::Calendar, C::CalendarResetAppearance) &&
        widgets.Apply(Widget::Organizer, C::OrganizerFrostedGlass) &&
        widgets.Apply(Widget::Organizer, C::OrganizerResetIcons) &&
        widgets.Apply(Widget::Moments, C::MomentsStyleLast) &&
        widgets.Apply(Widget::Moments, C::MomentsResetSlideshow) &&
        widgets.Apply(Widget::Pomodoro, C::PomodoroResetDuration) &&
        widgets.Apply(Widget::Countdown, C::CountdownResetCounting), "reset independent groups");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && widgets.Enabled(Widget::Moments), "restart after group resets");
    const auto slideshow = widgets.State(Widget::Moments);
    Check(slideshow.at("interval") == 8 && slideshow.at("shuffle") == false &&
        slideshow.at("items") == moments.at("items") && slideshow.at("style") == "2",
        "slideshow reset preserves appearance and photos");
    const auto counting = widgets.State(Widget::Countdown);
    Check(counting.at("mode") == "down" && counting.at("title") == event.at("title") &&
        counting.at("date") == event.at("date") && counting.at("style") == "1", "retain countdown event");
    Check(widgets.State(Widget::Weather).at("city") == "beijing" && widgets.State(Widget::Weather).at("style") == "1" &&
        widgets.State(Widget::Organizer).at("showNames") == true &&
        widgets.State(Widget::Organizer).at("material") == "frosted-glass", "retain city and organizer material");
    Check(widgets.Apply(Widget::Organizer, C::WidgetResetAppearance) &&
        widgets.State(Widget::Organizer).at("material") == "frosted-glass" &&
        widgets.State(Widget::Organizer).at("textColor") == 0xffffff, "reset organizer appearance through the controller");
    Check(widgets.State(Widget::Calendar).at("calendar").at("theme") == "spacious" &&
        widgets.State(Widget::TodayTodo).at("material") == "frosted-glass" &&
        widgets.State(Widget::Almanac).at("material") == "frosted-glass" &&
        widgets.State(Widget::Performance).at("style") == "1" && widgets.State(Widget::Music).at("width") == 400 &&
        widgets.State(Widget::Spectrum).at("style") == "pulse" && widgets.State(Widget::Pomodoro).at("focus") == 25,
        "persist group defaults");

    Check(widgets.Apply(Widget::Moments, C::MomentsRemoveFirst) &&
        widgets.State(Widget::Moments).at("items").at(0).at("name") == second.filename().u8string(),
        "remove one photo and retain the other");
    Check(widgets.Apply(Widget::Moments, C::MomentsClear) && widgets.Toggle(Widget::Moments, false) &&
        !window() && !widgets.Running(), "clear and disable Moments");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && !widgets.Running() &&
        widgets.State(Widget::Moments).at("items").empty(), "do not reimport a cleared list");
    Check(nlohmann::json::parse(std::ifstream(list)) == original && fs::exists(cover) && fs::exists(second),
        "preserve original preferences and source photos");
    widgets.Shutdown();

    // A migrated profile can have gaps: the user closed the primary checklist
    // and another instance individually, leaving only two visible lists.
    const auto model = current / "today-todo-preferences.json";
    auto item = nlohmann::json::parse(std::ifstream(model));
    for (int slot : {1, 2, 3}) {
        item["enabled"] = slot != 2;
        item["material"] = slot == 3 ? "solid" : "liquid-glass";
        std::ofstream(current / ("today-todo-preferences.json.instance-" + std::to_string(slot) + ".json")) << item;
    }
    Check(widgets.Initialize(options) && widgets.State(Widget::TodayTodo).at("instances") == 2,
        "restore only visible checklists");
    const auto secondList = static_cast<C>(static_cast<int>(C::TodayTodoInstanceFirst) + 1);
    Check(widgets.Apply(Widget::TodayTodo, secondList) && widgets.Apply(Widget::TodayTodo, C::WidgetResetAppearance) &&
        widgets.State(Widget::TodayTodo).at("material") == "frosted-glass", "reset only the selected checklist");
    const auto pauseFile = current / "today-todo-preferences.json.paused";
    Check(fs::create_directory(pauseFile) && !widgets.Toggle(Widget::TodayTodo, false) &&
        widgets.Running() && widgets.State(Widget::TodayTodo).at("instances") == 2,
        "failed pause must keep both checklists");
    Check(fs::remove(pauseFile) && widgets.Toggle(Widget::TodayTodo, false) && !widgets.Running(), "pause lists");
    widgets.Shutdown();
    Check(widgets.Initialize(options) && !widgets.Running() && widgets.Toggle(Widget::TodayTodo, true) &&
        widgets.State(Widget::TodayTodo).at("instances") == 2 &&
        widgets.State(Widget::TodayTodo).at("material") == "liquid-glass" &&
        widgets.Apply(Widget::TodayTodo, secondList) && widgets.State(Widget::TodayTodo).at("material") == "frosted-glass",
        "resume only the previously visible lists and preserve their distinct appearances across restart");
    widgets.Shutdown();
    CheckPerformanceColor(options, root / "performance");
    CheckPanelColor(options, root / "calendar-color", Widget::Calendar);
    CheckPanelColor(options, root / "checklist-color", Widget::TodayTodo);
    CheckOrganizerRename(options, root / "organizer");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool todoPage = argc == 3 && std::wstring_view(argv[2]) == L"--todo-page";
    if (argc != 2 && !todoPage) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto name = L"IceWidgets-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) { std::cerr << "FAIL: create private desktop\n"; return 1; }
    std::string failure;
    std::thread ui([&] {
        if (!SetThreadDesktop(desktop) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            failure = "initialize private UI thread";
            return;
        }
        layer::contextReader = [] { return layer::Context{}; };
        try {
            CheckNavigation();
            const auto parent = fs::absolute(argv[1]);
            DesktopWidgetOptions options;
            options.instance = GetModuleHandleW(nullptr);
            options.automaticDesktop = false;
            options.owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Isolated settings", WS_POPUP,
                0, 0, 740, 690, nullptr, nullptr, options.instance, nullptr);
            Check(options.owner != nullptr, "private settings owner");
            if (todoPage) CheckTodoPage(options, parent / name / "todo");
            else Scenario(options, parent / name, parent.parent_path() / "ui/assets/moments/cover.jpg");
            DestroyWindow(options.owner);
        } catch (const std::exception& error) { failure = error.what(); }
        layer::contextReader = {};
        CoUninitialize();
    });
    ui.join();
    CloseDesktop(desktop);
    if (!failure.empty()) { std::cerr << "FAIL: " << failure << '\n'; return 1; }
    std::cout << (todoPage ? "Shared to-do list without desktop widgets passed\n" :
        "Desktop widget navigation, preferences, Moments import and lifecycle passed\n");
    return 0;
}
