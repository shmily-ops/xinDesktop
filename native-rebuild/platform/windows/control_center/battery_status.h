#pragma once
#include <windows.h>

namespace lume::platform::windows::control_center {
struct BatteryStatus {
    int percent = -1;
    bool charging = false;
    bool plugged = false;

    bool operator!=(const BatteryStatus& other) const {
        return percent != other.percent || charging != other.charging || plugged != other.plugged;
    }
};

inline BatteryStatus BatteryFromPower(const SYSTEM_POWER_STATUS& power) {
    // UNKNOWN has every bit set, including the charging bit.
    if (power.BatteryFlag == BATTERY_FLAG_UNKNOWN || (power.BatteryFlag & BATTERY_FLAG_NO_BATTERY) ||
        power.BatteryLifePercent > 100) return {};
    const bool plugged = power.ACLineStatus == AC_LINE_ONLINE;
    const bool charging = (power.BatteryFlag & BATTERY_FLAG_CHARGING) && power.BatteryLifePercent < 100;
    return {power.BatteryLifePercent, charging, plugged};
}

inline BatteryStatus ReadBattery() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) ? BatteryFromPower(power) : BatteryStatus{};
}
} // namespace lume::platform::windows::control_center
