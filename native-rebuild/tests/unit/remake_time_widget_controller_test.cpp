#include "apps/settings-shell/widgets/time_widget_controller.h"
#include "core/settings/json_settings_codec.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/widget_ui/LumeWidgetColorPicker.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/widget_ui/resource.h"
#include "platform/windows/widget_ui/window_layer_policy.h"

#include <windows.h>
#include <objbase.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

namespace {
void Expect(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

bool Read(const std::string& path, std::string& value) {
    lume::platform::windows::LocalSettingsFileStore files;
    return files.Read(path, value);
}

bool Write(const std::string& path, const std::string& value) {
    lume::platform::windows::LocalSettingsFileStore files;
    return files.Write(path, value);
}

using Role = LumeWidgetMenu::Role;
using Mode = lume::clock::PositionMode;
using C = lume::ui::PageCommand;

HWND FindClock(HWND except = nullptr) {
    HWND clock = nullptr;
    while ((clock = FindWindowExW(nullptr, clock, L"LumeNativeDesktopClock", nullptr))) {
        if (clock != except && GetWindowThreadProcessId(clock, nullptr) == GetCurrentThreadId()) return clock;
    }
    return nullptr;
}

RECT ClockBounds(HWND clock) {
    RECT bounds{};
    Expect(clock && GetWindowRect(clock, &bounds), "read the clock's native bounds");
    return bounds;
}

void CheckAlignment(HWND clock, Mode mode) {
    const auto bounds = ClockBounds(clock);
    MONITORINFO monitor{sizeof(monitor)};
    Expect(GetMonitorInfoW(MonitorFromWindow(clock, MONITOR_DEFAULTTONEAREST), &monitor), "read the clock monitor");
    const auto work = monitor.rcWork;
    Expect(std::abs(bounds.left + bounds.right - work.left - work.right) <= 2 &&
           (mode != Mode::Center || std::abs(bounds.top + bounds.bottom - work.top - work.bottom) <= 2),
           "the native clock is aligned to its own monitor's work area");
}

// Replace only the final choice. The real clock HWND builds its menu and
// dispatches the command returned by the presenter to its own session.
void Choose(HWND clock, Role role, bool locked, Mode mode = Mode::Custom, UINT positionCommand = 0) {
    static thread_local Role choice;
    static thread_local bool lockState;
    static thread_local HWND source;
    static thread_local Mode selected;
    static thread_local UINT position;
    choice = role;
    lockState = locked;
    source = clock;
    selected = mode;
    position = positionCommand;
    LumeWidgetMenu::SetWidgetPresenter([](HWND owner, POINT, const std::vector<LumeWidgetMenu::Entry>& entries)
        -> std::optional<UINT> {
        Expect(owner == source, "the menu belongs to the right-clicked clock");
        UINT command = 0;
        bool sawLock = false;
        for (const auto& entry : entries) {
            if (entry.role == Role::Lock) {
                Expect(entry.checked == lockState, "the menu reflects this clock's position lock");
                sawLock = true;
            }
            if (entry.role != choice || !entry.enabled) continue;
            if (choice == Role::Position) {
                constexpr UINT options[]{IDM_LUME_WIDGET_POSITION, IDM_LUME_WIDGET_CENTER, IDM_LUME_WIDGET_CENTER_HORIZONTAL};
                Expect(entry.children.size() == 3, "position offers custom, center and horizontal center");
                for (std::size_t i = 0; i < entry.children.size(); ++i) {
                    const auto& item = entry.children[i];
                    Expect(item.command == options[i] && item.checked == (i == static_cast<std::size_t>(selected)),
                           "position checks only the current alignment");
                    if (item.command == position && item.enabled) command = item.command;
                }
                continue;
            }
            if (choice == Role::Action && entry.command != IDM_LUME_WIDGET_COLOR) continue;
            command = entry.command;
        }
        Expect(sawLock && command, "clock menu offers the requested action");
        return command;
    });
    SendMessageW(clock, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(clock), MAKELPARAM(100, 100));
    LumeWidgetMenu::SetWidgetPresenter(nullptr);
}

void CheckClockMenu(const std::string& path) {
    const auto name = L"LumeClockMenu-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    Expect(desktop != nullptr, "create private desktop for clock windows");
    std::thread ui([&] {
        namespace layer = lume::platform::windows::window_layer;
        Expect(SetThreadDesktop(desktop) && SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)),
               "initialize private clock thread");
        layer::contextReader = [] { return layer::Context{}; };
        lume::remake::TimeWidgetController controller;
        std::size_t opened = 0;
        const auto start = [&] {
            return controller.Initialize(GetModuleHandleW(nullptr), path, [] { return HWND{}; }, [] {},
                [&] { opened = controller.SelectedInstance(); });
        };
        Expect(start() && controller.Apply(C::ClockCenter) && controller.Settings().Active().positionMode == Mode::Center &&
               controller.InstanceCount() == 0 && !FindClock(), "preselect center without adding a clock");
        Expect(controller.Apply(C::ClockEnable), "show a fresh clock");
        const HWND first = FindClock();
        Expect(first && controller.InstanceCount() == 1, "one native clock");
        CheckAlignment(first, Mode::Center);
        Expect(controller.Apply(C::ClockResetPosition), "return to custom position");
        const auto before = ClockBounds(first);
        Choose(first, Role::Position, false, Mode::Custom, IDM_LUME_WIDGET_CENTER_HORIZONTAL);
        Expect(controller.Settings().Active().positionMode == Mode::Horizontal && ClockBounds(first).top == before.top,
               "horizontal center preserves the vertical position");
        CheckAlignment(first, Mode::Horizontal);
        Choose(first, Role::Position, false, Mode::Horizontal, IDM_LUME_WIDGET_CENTER);
        Expect(controller.Settings().Active().positionMode == Mode::Center, "center both axes from the menu");
        CheckAlignment(first, Mode::Center);
        const auto smaller = static_cast<C>(static_cast<int>(C::ClockScaleFirst) + 80 - lume::clock::kMinScalePercent);
        Expect(controller.Apply(smaller) && controller.Settings().Active().scale == 80 &&
               controller.Settings().Active().positionMode == Mode::Center, "the size slider retains centering");
        const auto resized = ClockBounds(first);
        Expect(resized.right - resized.left < before.right - before.left, "the slider resizes the native clock");
        CheckAlignment(first, Mode::Center);
        Choose(first, Role::Lock, false);
        Expect(controller.Settings().Active().locked, "lock the original clock");
        Choose(first, Role::Create, true);
        const HWND second = FindClock(first);
        Expect(second && controller.InstanceCount() == 2 && !opened, "plus creates a second clock without navigating");
        Expect(controller.SelectInstance(1), "start from the first clock's settings");
        static thread_local unsigned picks = 0;
        static thread_local lume::clock::Appearance initial;
        initial = controller.Settings().Active();
        LumeWidgetColorPicker::SetPresenter([](HWND, LumeWidgetColor& color, COLORREF) -> std::optional<bool> {
            const int rgb = (color.red << 16) | (color.green << 8) | color.blue;
            Expect(rgb == initial.color && color.alpha == initial.alpha, "picker receives the current clock color and alpha");
            color = {0xc6, 0x58, 0x48, 123};
            return ++picks == 2;
        });
        Choose(first, Role::Action, true);
        Expect(picks == 1 && controller.Settings().Active().color == initial.color &&
               controller.Settings().Active().alpha == initial.alpha &&
               controller.Settings().Active().customColor == initial.customColor, "cancel leaves the clock color unchanged");
        Choose(first, Role::Action, true);
        LumeWidgetColorPicker::SetPresenter(nullptr);
        const auto customColor = [&] {
            const auto& look = controller.Settings().Active();
            return look.customColor && look.color == 0xc65848 && look.alpha == 123;
        };
        Expect(picks == 2 && customColor(), "apply the color and opacity to the original clock");
        Choose(second, Role::Settings, false);
        Expect(opened == 2 && !controller.Settings().Active().locked, "gear selects this clock before opening settings");
        Expect(controller.Settings().Active().positionMode == Mode::Custom, "the new clock starts independently positioned");
        Choose(second, Role::Position, false, Mode::Custom, IDM_LUME_WIDGET_CENTER_HORIZONTAL);
        Expect(controller.Settings().Active().positionMode == Mode::Horizontal && controller.SelectInstance(1) &&
               controller.Settings().Active().positionMode == Mode::Center && controller.SelectInstance(2) &&
               controller.Settings().Active().positionMode == Mode::Horizontal, "each instance retains its own position mode");
        Expect(!controller.Settings().Active().customColor && controller.Settings().Active().color == initial.color &&
               controller.Settings().Active().alpha == initial.alpha, "the second clock retains its own color");
        Choose(second, Role::Close, false);
        Expect(!IsWindow(second) && IsWindow(first) && controller.InstanceCount() == 1 &&
               controller.Settings().Active().locked, "remove just the second clock");
        controller.Shutdown();
        Expect(start() && controller.Running() && controller.InstanceCount() == 1 &&
               controller.Settings().Active().locked, "only the locked original returns after restart");
        Expect(customColor(), "restore the chosen color and opacity after restart");
        Expect(controller.Settings().Active().positionMode == Mode::Center && controller.Settings().Active().scale == 80,
               "restore the clock's alignment and size after restart");
        CheckAlignment(FindClock(), Mode::Center);
        Choose(FindClock(), Role::Position, true, Mode::Center, IDM_LUME_WIDGET_CENTER_HORIZONTAL);
        Expect(controller.Settings().Active().positionMode == Mode::Horizontal, "restored center state is checked in the menu");
        controller.Shutdown();
        layer::contextReader = {};
        CoUninitialize();
    });
    ui.join();
    CloseDesktop(desktop);
}
}  // namespace

int main() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() /
        (L"LumeTimeWidgetController-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root / L"legacy", error);
    Expect(!error, "create isolated preferences directory");
    fs::create_directories(root / L"remake", error);
    Expect(!error, "create isolated remake directory");

    const auto legacyPath = (root / L"legacy" / L"ui-preferences.json").u8string();
    const auto targetPath = (root / L"remake" / L"desktop-clock.json").u8string();
    lume::settings::SettingsSnapshot oldSettings;
    oldSettings.clock.enabled = true;
    oldSettings.clock.style = "mond";
    auto& profile = oldSettings.clock.Active();
    profile.x = 1234;
    profile.y = 567;
    profile.locked = true;
    profile.scale = 130;
    profile.color = 0x234567;
    profile.customColor = true;
    auto& card = oldSettings.clock.profiles[lume::clock::Index(lume::clock::Style::AnalogClassic)];
    card.width = 278;
    card.height = 241;
    card.legacySize = true;
    lume::settings::JsonSettingsCodec codec;
    std::string legacyBytes;
    Expect(codec.Encode(oldSettings, legacyBytes), "encode isolated legacy preferences");
    Expect(Write(legacyPath, legacyBytes), "write isolated legacy preferences");
    Expect(Write(legacyPath + ".instance-2.json.bak", legacyBytes) &&
           Write(legacyPath + ".instance-15.json", legacyBytes) && Write(legacyPath + ".paused", "2\n"),
           "paused extra clock with only a backup");

    auto initialize = [](lume::remake::TimeWidgetController& controller, const std::string& target) {
        return controller.Initialize(GetModuleHandleW(nullptr), target,
            [] { return static_cast<HWND>(nullptr); }, [] {}, [] {});
    };
    {
        lume::remake::TimeWidgetController controller;
        Expect(initialize(controller, targetPath), "initialize a fresh clock");
        Expect(controller.Ready() && !controller.Running() && controller.InstanceCount() == 0,
               "the original shell's clocks are not imported");
        const auto& imported = controller.Settings();
        Expect(imported.style == lume::settings::ClockSettings{}.style && !imported.enabled,
               "the new version starts with the default clock switched off");
        for (const auto& value : imported.profiles)
            Expect(value.scale == 100 && !value.width && !value.height && !value.legacySize &&
                   !value.locked && !value.customColor, "inactive clock styles also regain their default geometry");
        std::string preserved;
        Expect(Read(legacyPath, preserved) && preserved == legacyBytes,
               "legacy source preferences remain byte-for-byte unchanged");
        Expect(!fs::exists(fs::u8path(targetPath + ".instance-2.json")) &&
               !fs::exists(fs::u8path(targetPath + ".instance-15.json")) &&
               !fs::exists(fs::u8path(targetPath + ".paused")),
               "no old paused slots or secondary instances are carried over");
        controller.Shutdown();
    }

    // Simulate customizations saved after the update, including an inactive profile.
    oldSettings.clock.enabled = false;
    std::string custom;
    Expect(codec.Encode(oldSettings, custom) && Write(targetPath, custom) &&
        Write(targetPath + ".instance-2.json", custom) && Write(targetPath + ".paused", "2\n"),
        "persist later user edits to both clocks");
    // Once the new file exists, later changes to the old file must not replace
    // the new host's source of truth.
    auto changedLegacy = oldSettings;
    changedLegacy.clock.style = "simple";
    std::string changedLegacyBytes;
    Expect(codec.Encode(changedLegacy, changedLegacyBytes) && Write(legacyPath, changedLegacyBytes),
           "change the source file after the upgrade");
    {
        lume::remake::TimeWidgetController controller;
        Expect(initialize(controller, targetPath), "restart from remake preferences");
        Expect(controller.Settings().style == "mond" && controller.Settings().Active().x == 1234 &&
               controller.Settings().Active().scale == 130,
               "an existing remake file takes precedence over later legacy changes");
        const lume::settings::ClockSettings defaults;
        Expect(controller.Apply(C::ClockResetAppearance), "reset clock appearance");
        const auto& clock = controller.Settings();
        Expect(clock.style == defaults.style && clock.Active().scale == defaults.Active().scale &&
            clock.Active().locked && clock.Active().x == 1234 && clock.Active().y == 567 && !clock.enabled &&
            clock.profiles[lume::clock::Index(lume::clock::ParseStyle("mond"))].color == 0x234567,
            "appearance keeps the position, lock, visibility and inactive profile");
        Expect(controller.Apply(C::ClockMaterialFrosted) && controller.Apply(C::ClockResetPosition),
            "reset clock position");
        const auto& positioned = controller.Settings().Active();
        Expect(positioned.x == defaults.Active().x && positioned.y == defaults.Active().y &&
            positioned.locked && positioned.material == lume::clock::kMaterialFrosted,
            "position keeps the selected appearance");
        std::string other;
        Expect(Read(targetPath + ".instance-2.json", other) && codec.Decode(other, oldSettings) &&
            oldSettings.clock.style == "mond" && oldSettings.clock.Active().x == 1234,
            "reset does not affect a paused sibling");
        controller.Shutdown();
    }

    // A damaged legacy file must never block startup or seed the new clock.
    const auto fallbackLegacy = (root / L"legacy" / L"fallback.json").u8string();
    const auto fallbackTarget = (root / L"remake" / L"fallback-clock.json").u8string();
    const std::string invalid = "{";
    Expect(Write(fallbackLegacy, invalid) && Write(fallbackLegacy + ".bak", legacyBytes),
           "write a damaged primary and valid legacy backup");
    {
        lume::remake::TimeWidgetController controller;
        Expect(initialize(controller, fallbackTarget), "ignore the damaged original profile");
        Expect(controller.Settings().style == lume::settings::ClockSettings{}.style && !controller.Running(),
               "no inherited clock state");
        std::string stillInvalid, stillBackup;
        Expect(Read(fallbackLegacy, stillInvalid) && stillInvalid == invalid &&
               Read(fallbackLegacy + ".bak", stillBackup) && stillBackup == legacyBytes,
               "legacy primary and backup remain unchanged");
        controller.Shutdown();
    }

    const auto protectedTarget = (root / L"remake" / L"protected-clock.json").u8string();
    const std::string future = R"({"schemaVersion":999,"clock":{"enabled":true,"title":"new source"}})";
    {
        lume::remake::TimeWidgetController controller;
        Expect(Write(protectedTarget, future) && Write(protectedTarget + ".bak", legacyBytes),
               "write a newer target with a supported backup");
        std::string primary, backup;
        Expect(!initialize(controller, protectedTarget) && !controller.Ready() &&
               Read(protectedTarget, primary) && primary == future &&
               Read(protectedTarget + ".bak", backup) && backup == legacyBytes &&
               !fs::exists(fs::u8path(protectedTarget + ".corrupt")),
               "never replace or isolate a newer clock profile during migration");
        Expect(Write(protectedTarget, std::string(8193, ' ')) &&
               !initialize(controller, protectedTarget) &&
               Read(protectedTarget, primary) && primary.size() == 8193,
               "a clock beyond the codec limit stays intact");
        Expect(fs::remove(fs::u8path(protectedTarget)) && initialize(controller, protectedTarget) &&
               !controller.Running() && controller.Settings().Active().scale == 100,
               "retry and recover the backup after removing an incompatible primary");
        controller.Shutdown();
    }

    CheckClockMenu((root / L"remake" / L"menu-clock.json").u8string());
    fs::remove_all(root, error);
    Expect(!error, "remove isolated preferences directory");
    std::cout << "remake time widget controller passed\n";
    return 0;
}
