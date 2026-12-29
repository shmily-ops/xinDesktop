#pragma once
#include "core/taskbar/taskbar_state.h"

namespace lume::remake {
constexpr taskbar::Preferences DefaultTaskbarPreferences() {
    return {true, true, true, taskbar::HideBehavior::FullyHidden};
}
} // namespace lume::remake
