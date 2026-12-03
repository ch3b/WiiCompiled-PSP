#pragma once

#include <game/system/Random.hh>

namespace Kinoko::System {

// 8073EFA8. A qualifying approach gets a single draw until the gate clears.
class CpuDriftApproach {
public:
    [[nodiscard]] bool update(bool enabled, u8 threshold, bool midpoint, Random &raceRandom) {
        if (!enabled) {
            latched_ = false;
            return false;
        }
        if (latched_) {
            return false;
        }
        latched_ = true;
        const auto draw = midpoint ? 50u : raceRandom.getU32(100);
        return draw < threshold;
    }

private:
    bool latched_ = false;
};

} // namespace Kinoko::System
