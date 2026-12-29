#pragma once

namespace lume::platform::windows {
struct PerformanceDemand {
    bool cpu = false, memory = false, network = false, gpu = false;

    static constexpr PerformanceDemand All() { return {true, true, true, true}; }
    constexpr bool Any() const { return cpu || memory || network || gpu; }
    constexpr bool operator==(PerformanceDemand other) const {
        return cpu == other.cpu && memory == other.memory && network == other.network && gpu == other.gpu;
    }
    constexpr bool operator!=(PerformanceDemand other) const { return !(*this == other); }
};
}
