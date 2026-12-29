#include "core/clock/clock_controller.h"
#include <algorithm>
#include <cmath>
#include <utility>
namespace lume::clock {
namespace {
void Select(settings::ClockSettings& state, Style style) {
    const auto previous = state.Active();
    state.style = StyleName(style);
    state.Active().x = previous.x;
    state.Active().y = previous.y;
    state.Active().positionMode = previous.positionMode;
    if (!ValidMaterial(style, state.Active().material)) state.Active().material = kMaterialLiquid;
}
}
ClockController::ClockController(settings::ClockSettings initial, IClockRuntime& runtime, Save save)
    : state_(std::move(initial)), runtime_(runtime), save_(std::move(save)) {
    // A clock still set to a retired style shows its replacement from now on.
    state_.style = StyleName(Shown(ParseStyle(state_.style)));
}
bool ClockController::Restore() {
    const bool ok = runtime_.Apply(state_.enabled, ParseStyle(state_.style), state_.Active());
    error_ = ok ? "" : "runtime";
    return ok;
}
bool ClockController::RestoreStyle(std::optional<Style> fallback) {
    if (fallback) {
        if (Index(*fallback) >= kStyleCount || Retired(*fallback)) return false;
        if (!suspended_) suspended_ = ParseStyle(state_.style);
        Select(state_, *fallback);
    } else if (suspended_) {
        Select(state_, *suspended_);
        suspended_.reset();
    }
    if (Restore()) return true;
    // Do not roll back to a style that is no longer available.
    runtime_.Apply(false, ParseStyle(state_.style), state_.Active());
    return false;
}
bool ClockController::Handle(Action action) {
    if (action.type == ActionType::Center || action.type == ActionType::CenterHorizontal) {
        if (!Running()) return false;
        error_ = "";
        if (action.type == ActionType::Center) runtime_.Center(); else runtime_.CenterHorizontally();
        return *error_ == '\0';
    }
    auto next = state_;
    auto& p = next.Active();
    switch (action.type) {
    case ActionType::Enable:
        if (action.value != 0 && action.value != 1) return false;
        next.enabled = action.value != 0; break;
    case ActionType::SelectStyle:
        if (action.value < 0 || static_cast<std::size_t>(action.value) >= kStyleCount) return false;
        if (Retired(static_cast<Style>(action.value))) return false;
        Select(next, static_cast<Style>(action.value));
        break;
    case ActionType::Scale:
        if (action.value < kMinScalePercent || action.value > 300 || action.value % 10 != 0) return false;
        if (p.width && IsCard(ParseStyle(next.style))) {
            // Clamp the setting itself so returning the size slider to its previous
            // value also returns the card to its previous dimensions at a size limit.
            const int minScale = 10 * static_cast<int>(std::ceil(
                static_cast<double>(p.scale * kCardMinExtent) / (10 * std::min(p.width, p.height))));
            const int maxScale = 10 * (p.scale * kCardMaxExtent / (10 * std::max(p.width, p.height)));
            action.value = std::clamp(action.value, minScale, maxScale);
            const double factor = static_cast<double>(action.value) / p.scale;
            p.width = static_cast<int>(std::lround(p.width * factor));
            p.height = static_cast<int>(std::lround(p.height * factor));
        }
        p.scale = action.value;
        if (!IsCard(ParseStyle(next.style)) || (!p.width && !p.height)) p.legacySize = false;
        break;
    case ActionType::Position:
        p.x = action.value; p.y = action.secondary;
        p.positionMode = action.positionMode;
        break;
    case ActionType::Bounds:
        if (!IsCard(ParseStyle(next.style)) || p.locked ||
            !ValidCardExtent(action.width) || !ValidCardExtent(action.height)) return false;
        p.x = action.value; p.y = action.secondary;
        p.positionMode = PositionMode::Custom;
        p.width = action.width; p.height = action.height;
        break;
    case ActionType::ScaleAndPosition:
        if (IsCard(ParseStyle(next.style)) || action.scale < kMinScalePercent || action.scale > 300 || action.scale % 10 != 0) return false;
        p.x = action.value; p.y = action.secondary;
        p.positionMode = PositionMode::Custom;
        if (p.legacySize) {
            action.scale = ((action.scale * 8 + 50) / 100) * 10;
            p.legacySize = false;
        }
        p.scale = action.scale;
        break;
    case ActionType::Color: p.color = action.value; p.alpha = action.secondary; p.customColor = true; break;
    case ActionType::Accent: p.accent = action.value; p.accentAlpha = action.secondary; break;
    case ActionType::PanelColor: p.panelColor=action.value;p.panelAlpha=action.secondary;break;
    case ActionType::ShowDate: p.showDate = action.value != 0; break;
    case ActionType::TwelveHour: p.twelveHour = action.value != 0; break;
    case ActionType::AnimateFlip: p.animateFlip = action.value != 0; break;
    case ActionType::Grid: p.grid = action.value != 0; break;
    case ActionType::Lock:
        if (action.value != 0 && action.value != 1) return false;
        p.locked = action.value != 0; break;
    case ActionType::Material:
        if (!ValidMaterial(ParseStyle(next.style), action.value)) return false;
        p.material = action.value; break;
    case ActionType::ResetPosition: {
        const auto defaults = DefaultProfiles()[Index(ParseStyle(next.style))];
        p.x = defaults.x;
        p.y = defaults.y;
        p.positionMode = PositionMode::Custom;
        break;
    }
    case ActionType::ResetAppearance: {
        const settings::ClockSettings defaults;
        next.style = defaults.style;
        next.Active() = defaults.Active();
        next.Active().x = state_.Active().x;
        next.Active().y = state_.Active().y;
        next.Active().positionMode = state_.Active().positionMode;
        next.Active().locked = state_.Active().locked;
        break;
    }
    case ActionType::Reset: {
        const auto defaults = DefaultProfiles()[Index(ParseStyle(next.style))];
        p.scale = defaults.scale;
        p.color = defaults.color;
        p.alpha = defaults.alpha;
        p.customColor = defaults.customColor;
        p.showDate=defaults.showDate; p.twelveHour=defaults.twelveHour;
        p.animateFlip=defaults.animateFlip; p.grid=defaults.grid;
        p.accent=defaults.accent; p.accentAlpha=defaults.accentAlpha;
        p.panelColor=defaults.panelColor;p.panelAlpha=defaults.panelAlpha;
        p.material = defaults.material;
        p.legacySize = defaults.legacySize;
        p.width = defaults.width;
        p.height = defaults.height;
        break;
    }
    default: return false;
    }
    if (!ValidAppearance(next.Active()) || !ValidMaterial(ParseStyle(next.style), next.Active().material)) return false;
    if (!runtime_.Apply(next.enabled, ParseStyle(next.style), next.Active())) {
        error_ = runtime_.Apply(state_.enabled, ParseStyle(state_.style), state_.Active()) ? "runtime" : "rollback";
        return false;
    }
    const bool choosing = action.type == ActionType::SelectStyle || action.type == ActionType::ResetAppearance;
    const auto persist = [&] {
        if (!suspended_ || choosing) return save_(next);
        auto preferred = next;
        Select(preferred, *suspended_);
        return save_(preferred);
    };
    if (!persist()) {
        error_ = runtime_.Apply(state_.enabled, ParseStyle(state_.style), state_.Active()) ? "save" : "rollback";
        return false;
    }
    if (choosing) suspended_.reset();
    state_ = std::move(next);
    error_ = "";
    return true;
}
void ClockController::Shutdown() { runtime_.Shutdown(); }
}
