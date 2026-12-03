#pragma once

#include "game/system/KPadController.hh"

#include <cstdint>
#include <limits>

namespace Kinoko::System {

struct CpuRaceFrame {
    u16 buttons = 0;
    f32 steering = 0.0f;
    Trick trick = Trick::None;
};

// The 80732A70 packet work starts neutral each tick. Recovery runs first,
// then trick, speed, and the three driving strategies in member order.
template<class Recover, class TrickAction, class Speed, class Driving,
        class Secondary, class FinalAction>
[[nodiscard]] CpuRaceFrame BuildCpuRaceFrame(Recover recover, TrickAction trick,
        Speed speed, Driving driving, Secondary secondary, FinalAction finalAction) {
    CpuRaceFrame frame;
    recover(frame);
    trick(frame);
    speed(frame);
    driving(frame);
    secondary(frame);
    finalAction(frame);
    return frame;
}

// Source 80732BDC and 8051E9E8 store the low byte of trunc(7) + trunc(7 * steer).
[[nodiscard]] inline u8 CpuRawHorizontalStick(f32 steer) {
    constexpr f32 stickCenter = 7.0f;
    const f32 scaled = stickCenter * steer;
    if (scaled >= 0x1p31f) {
        return static_cast<u8>(std::uint32_t(std::numeric_limits<std::int32_t>::max()) + 7u);
    }
    // The reference produces the signed low bound for NaN and negative overflow.
    if (!(scaled > -0x1p31f)) {
        return static_cast<u8>(std::uint32_t(std::numeric_limits<std::int32_t>::min()) + 7u);
    }
    return static_cast<u8>(std::uint32_t(static_cast<std::int32_t>(scaled)) + 7u);
}

inline bool SubmitCpuRaceInput(KPadHostController &pad, u16 buttons, f32 steer, u8 rawY, Trick trick) {
    return pad.setInputsRawStick(buttons, CpuRawHorizontalStick(steer), rawY, trick);
}

inline bool SubmitCpuRaceInput(KPadHostController &pad, const CpuRaceFrame &frame) {
    // 80732A70 resets vertical input to neutral. 80732BDC only replaces X.
    return SubmitCpuRaceInput(pad, frame.buttons, frame.steering, 7u, frame.trick);
}

} // namespace Kinoko::System
