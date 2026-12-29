#pragma once
#include "apps/shell/material_selection_request.h"
#include "apps/shell/picker_graphics.h"
#include "apps/shell/widget_style_access.h"
#include "core/clock/clock_controller.h"
#include "core/ui/clock_page_state.h"
#include "core/ui/page_bridge.h"
#include "platform/windows/clock_runtime.h"
#include "platform/windows/widget_ui/LumeWidgetPositionEditor.h"
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace lume::shell {
// One time widget: its window, its controller and where its settings are
// kept. The first one saves into the application's settings file; those
// added with 新建时间 each save into a file of their own (the caller's Save).
// Shaped like the other widget sessions so that WidgetInstances can hold it.
class ClockSession final {
public:
    using Notify = std::function<void(const std::wstring&, bool)>;
    enum class Alignment { Once, Persistent };
    ClockSession(HINSTANCE instance, settings::ClockSettings initial, clock::ClockController::Save save,
                 Notify notify, std::function<void()> openSettings, Alignment alignment = Alignment::Once)
        : notify_(std::move(notify)), openSettings_(std::move(openSettings)),
          runtime_(instance, [this](clock::Action action) { Native(action); }),
          controller_(std::move(initial), runtime_, std::move(save)), alignment_(alignment) {}
    ClockSession(const ClockSession&) = delete;
    ClockSession& operator=(const ClockSession&) = delete;

    bool Restore() {
        restored_ = true;
        return Restricted() ? controller_.RestoreStyle(clock::Style::Welfare) : controller_.Restore();
    }
    void SetMembership(bool member, std::function<void()> request) {
        requestMembership_ = std::move(request);
        if (member_ == member) return;
        member_ = member;
        if (!restored_ || stopped_) return;
        if (Restricted()) controller_.RestoreStyle(clock::Style::Welfare);
        else if (member_ && controller_.UsingFallback()) controller_.RestoreStyle(std::nullopt);
    }
    void Shutdown() { stopped_ = true; controller_.Shutdown(); }
    bool Running() const { return controller_.Running(); }
    HWND Handle() const { return runtime_.Handle(); }
    const settings::ClockSettings& Snapshot() const { return controller_.Snapshot(); }
    std::wstring State() const { return ui::ClockPageState(controller_); }
    // The time widget has no material permission step; kept for the group.
    void SetMaterialSelectionHandler(MaterialSelectionHandler) {}
    // 新建时间 in the right-click menu.
    void SetCreateHandler(std::function<void()> handler) { create_ = std::move(handler); }
    // Whose glass settings and corner radius this time widget uses (glass_scope.h).
    void SetGlassScope(uint32_t scope) { runtime_.SetGlassScope(scope); }
    void SetWeather(clock::Weather value) { runtime_.SetWeather(std::move(value)); }
    bool WeatherRequested() const { return Snapshot().enabled&&clock::UsesWeather(clock::ParseStyle(Snapshot().style)); }

    // owner: the window the colour and position pickers open over.
    std::optional<std::wstring> HandlePage(ui::PageCommand command, HWND owner) {
        if (stopped_) return {};
        if (command == ui::PageCommand::ClockColor || command == ui::PageCommand::ClockAccent ||
            command == ui::PageCommand::ClockPanelColor || command == ui::PageCommand::ClockPosition) {
            Edit(command, owner);
            return State();
        }
        auto action = ui::ClockActionForPage(command);
        if (!action || Blocked(*action)) return {};
        if (alignment_ == Alignment::Persistent && !Running() &&
            (action->type == clock::ActionType::Center || action->type == clock::ActionType::CenterHorizontal)) {
            // No window to measure yet. Resolve the saved mode on the first render.
            const auto& p = Snapshot().Active();
            action->positionMode = action->type == clock::ActionType::Center ?
                clock::PositionMode::Center : clock::PositionMode::Horizontal;
            action->type = clock::ActionType::Position;
            action->value = p.x;
            action->secondary = p.y;
        }
        controller_.Handle(*action);
        return State();
    }

private:
    bool Restricted() const {
        return !member_ && MemberClockStyle(static_cast<int>(clock::ParseStyle(Snapshot().style)));
    }
    bool Blocked(const clock::Action& action) const {
        if (member_ || action.type != clock::ActionType::SelectStyle || !MemberClockStyle(action.value)) return false;
        if (const auto request = requestMembership_) request();
        return true;
    }
    // What the widget's own window asks for: its menu, a drag, a resize.
    void Native(clock::Action action) {
        if (stopped_ || Blocked(action)) return;
        if (action.type == clock::ActionType::OpenSettings) { if (const auto open = openSettings_) open(); return; }
        if (action.type == clock::ActionType::Create) { if (const auto another = create_) another(); return; }
        // The original shell's center commands only assign coordinates.
        if (alignment_ == Alignment::Once) action.positionMode = clock::PositionMode::Custom;
        const bool ok = controller_.Handle(action);
        if (notify_) notify_(State(), !ok);
    }
    void Edit(ui::PageCommand command, HWND owner) {
        if (!owner || !IsWindow(owner)) return;
        PickerGraphics graphics;
        if (!graphics.Ready()) return;
        const auto p = controller_.Snapshot().Active();
        if (command == ui::PageCommand::ClockColor || command == ui::PageCommand::ClockAccent || command == ui::PageCommand::ClockPanelColor) {
            const bool accent=command==ui::PageCommand::ClockAccent;
            const bool panel=command==ui::PageCommand::ClockPanelColor;
            const int rgb=panel?p.panelColor:accent?p.accent:p.color;
            const int background=clock::DefaultProfiles()[clock::Index(clock::ParseStyle(controller_.Snapshot().style))].panelColor;
            LumeWidgetColor color{static_cast<BYTE>((rgb >> 16) & 255), static_cast<BYTE>((rgb >> 8) & 255),
                                  static_cast<BYTE>(rgb & 255), static_cast<BYTE>(panel?p.panelAlpha:accent?p.accentAlpha:p.alpha)};
            if (LumeWidgetColorPicker::Show(owner, color, panel?RGB((background>>16)&255,(background>>8)&255,background&255):
                accent?RGB(0,122,255):RGB(255,255,255)) && !stopped_)
                controller_.Handle({panel?clock::ActionType::PanelColor:accent?clock::ActionType::Accent:clock::ActionType::Color,
                    (color.red << 16) | (color.green << 8) | color.blue, color.alpha});
        } else {
            const auto position = runtime_.CurrentPosition();
            int x = position.x, y = position.y;
            if (LumeWidgetPositionEditor::Show(owner, x, y) && !stopped_) controller_.Handle({clock::ActionType::Position, x, y});
        }
    }

    Notify notify_;
    std::function<void()> openSettings_, create_, requestMembership_;
    platform::windows::NativeClockRuntime runtime_;
    clock::ClockController controller_;
    Alignment alignment_;
    // Legacy hosts without an account integration keep their original policy.
    bool member_ = true, restored_ = false, stopped_ = false;
};
}  // namespace lume::shell
