#include "core/desktop_icons/desktop_icons_policy.h"
#include <stdexcept>

namespace lume::desktop_icons {
bool Valid(const Preferences& preferences) noexcept {
    return preferences.autoHideDelay >= 3 && preferences.autoHideDelay <= 60;
}
bool MakesVisible(Change change) noexcept {
    return change == Change::ShowManually || change == Change::RestoreAutomatically ||
           change == Change::RestoreOnStop || change == Change::RestoreFully;
}
Policy::Policy(Preferences preferences) : preferences_(preferences) {
    if (!Valid(preferences)) throw std::invalid_argument("desktop icon delay");
}
bool Policy::Configure(const Preferences& preferences) noexcept {
    if (!Valid(preferences)) return false;
    preferences_ = preferences;
    if (!preferences.enabled) Detached();
    // Transfer an existing hide without briefly showing the icons. A previous
    // manual hide must outlive full hiding, including across Explorer restarts.
    else if (preferences.fullyHidden && AutoHidden()) hiddenBy_ = Owner::Full;
    else if (!preferences.fullyHidden && FullyHidden() && preferences.manuallyHidden) hiddenBy_ = Owner::Manual;
    return true;
}
void Policy::Detached() noexcept { hiddenBy_ = Owner::None; }
Change Policy::Attached(const Observation& o) const noexcept {
    if (!preferences_.enabled || !o.available || !o.visible) return Change::None;
    if (preferences_.fullyHidden) return Change::HideFully;
    return preferences_.manuallyHidden ? Change::HideManually : Change::None;
}
Change Policy::ManualToggle(const Observation& o) const noexcept {
    if (!preferences_.enabled || preferences_.fullyHidden || !o.available) return Change::None;
    return o.visible ? Change::HideManually : Change::ShowManually;
}
Change Policy::Tick(const Observation& o) noexcept {
    if (!preferences_.enabled || !o.available) return Change::None;
    if (o.visible) hiddenBy_ = Owner::None; // An external show cancels our old ownership.
    if (preferences_.fullyHidden) return o.visible ? Change::HideFully : Change::None;
    if (FullyHidden()) return Change::RestoreFully;
    // Turning off idle hiding should release only icons hidden by this policy.
    if (!preferences_.enableAutoHide) return AutoHidden() ? Change::RestoreAutomatically : Change::None;
    if (!o.inputKnown) return Change::None;
    if (o.visible) {
        const auto idle = std::uint32_t(o.now - o.lastInput);
        return !o.fullscreen && idle >= static_cast<std::uint32_t>(preferences_.autoHideDelay) * 1000U
            ? Change::HideAutomatically : Change::None;
    }
    // Compare ages rather than ordering DWORD ticks: GetTickCount wraps at 49.7 days.
    return AutoHidden() && preferences_.showIconsOnAnyInput && o.lastInput != inputAtHide_ &&
           std::uint32_t(o.now - o.lastInput) <= std::uint32_t(o.now - hiddenAt_)
        ? Change::RestoreAutomatically : Change::None;
}
Change Policy::DesktopInput(const Observation& o, bool buttonDown) const noexcept {
    return preferences_.enabled && !preferences_.fullyHidden && o.available && !o.visible && AutoHidden() &&
           preferences_.showIconsOnAnyInput &&
           (buttonDown || o.mouseX != mouseXAtHide_ || o.mouseY != mouseYAtHide_)
        ? Change::RestoreAutomatically : Change::None;
}
Change Policy::Stop(const Observation& o) const noexcept {
    return o.available && !o.visible && hiddenBy_ != Owner::None ? Change::RestoreOnStop : Change::None;
}
void Policy::Confirm(Change change, const Observation& o) noexcept {
    if (change == Change::None || !o.available || o.visible != MakesVisible(change)) return;
    if (change == Change::HideAutomatically) {
        hiddenBy_ = Owner::Idle;
        hiddenAt_ = o.now;
        inputAtHide_ = o.lastInput;
        mouseXAtHide_ = o.mouseX;
        mouseYAtHide_ = o.mouseY;
    } else if (change == Change::HideFully) {
        hiddenBy_ = Owner::Full;
    } else if (change == Change::HideManually) {
        hiddenBy_ = Owner::Manual;
        preferences_.manuallyHidden = true;
    } else {
        hiddenBy_ = Owner::None;
        if (change == Change::ShowManually) preferences_.manuallyHidden = false;
    }
}
std::optional<std::uint32_t> Policy::NextWake(const Observation& o) const noexcept {
    if (!preferences_.enabled || !o.available) return {};
    if (preferences_.fullyHidden) {
        if (o.visible) return 1000; // Retry only until hidden; external shows notify the runtime.
        return {};
    }
    if (FullyHidden() && !o.visible) return 1000;
    if (!preferences_.enableAutoHide) {
        if (AutoHidden() && !o.visible) return 1000; // Retry a failed restore.
        return {};
    }
    if (!o.visible) {
        if (AutoHidden() && preferences_.showIconsOnAnyInput) return 500;
        return {};
    }
    if (!o.inputKnown || o.fullscreen) return 1000;
    const auto threshold = static_cast<std::uint32_t>(preferences_.autoHideDelay) * 1000U;
    const auto idle = std::uint32_t(o.now - o.lastInput);
    return idle >= threshold ? 1U : threshold - idle;
}
}  // namespace lume::desktop_icons
