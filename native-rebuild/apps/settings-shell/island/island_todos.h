#pragma once
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "apps/shell/island_adapter.h"

namespace lume::remake {

// Created by the settings host, not by each island mirror. A calendar or
// task view can request the store without enabling a desktop widget.
class IslandTodos {
public:
    explicit IslandTodos(DesktopWidgetController& widgets) : widgets_(widgets) {}

    platform::windows::IslandTodoSource Source(std::function<void()> openPage) {
        using namespace platform::windows;
        IslandTodoSource source;
        source.forDay = [this](calendar::Date day) { return Adapter().ForDay(day); };
        source.hasTodos = [this](calendar::Date day) { return Adapter().HasTodos(day); };
        source.find = [this](const std::string& id) { return Adapter().Find(id); };
        source.toggle = [this](const IslandTodo& row) { Adapter().Toggle(row); };
        source.remove = [this](const IslandTodo& row) { Adapter().Remove(row); };
        source.writable = [this] {
            const auto tasks = widgets_.SharedTodos();
            return tasks && tasks->Read().writable;
        };
        source.openCalendar = std::move(openPage);
        source.openTask = [this](const std::string& id) {
            if (!id.empty()) widgets_.OpenTask({}, id);
        };
        source.edit = [this](const std::string& id, calendar::Date day) { widgets_.OpenTask(day, id); };
        return source;
    }
    void Changed() { if (adapter_) adapter_->Changed(); }
    void Detach() { adapter_.reset(); }

private:
    shell::IslandTodoAdapter& Adapter() {
        if (!adapter_) adapter_.emplace(widgets_.SharedTodos());
        return *adapter_;
    }
    DesktopWidgetController& widgets_;
    std::optional<shell::IslandTodoAdapter> adapter_;
};
} // namespace lume::remake
