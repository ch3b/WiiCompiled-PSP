#pragma once

#include <cstdint>

namespace RaceFx {

enum class SlipstreamEffect { Preview, Release };
enum class SlipstreamCommand { Create, FollowFade, Kill, SetColor, SetScale, SetMatrix, Update };

struct SlipstreamInputs {
    bool charging;
    bool releasing;
    bool suppressed185;
    bool suppressed150;
    bool restartPulse;
    bool hasScaleOverride;
};

struct SlipstreamPresentation {
    int pulseTick = -1;
    bool wasReleasing = false;

    // PAL 8069B748. The effect adapter binds the actor's authored matrix
    // and scale. Lifecycle queries sample the handle after preceding calls.
    template<class Effects>
    void Step(const SlipstreamInputs& input, Effects& effects)
    {
        constexpr auto preview = SlipstreamEffect::Preview;
        constexpr auto release = SlipstreamEffect::Release;
        constexpr auto create = SlipstreamCommand::Create;
        const bool permitted = !input.suppressed185 && !input.suppressed150;
        const auto follow = [&](SlipstreamEffect effect) {
            if (input.hasScaleOverride) effects.Apply(effect, SlipstreamCommand::SetScale);
            effects.Apply(effect, SlipstreamCommand::Update);
        };
        const auto attach = [&](SlipstreamEffect effect, SlipstreamCommand operation) {
            effects.Apply(effect, operation);
            effects.Apply(effect, SlipstreamCommand::SetMatrix);
        };

        if (effects.Allocated(preview)) {
            if (input.charging && permitted) {
                attach(preview, create);
                follow(preview);
            } else if (effects.Active(preview)) {
                attach(preview, SlipstreamCommand::FollowFade);
                follow(preview);
            }
        }
        const bool releasing = input.releasing && permitted;
        if (releasing && effects.Allocated(release)) {
            attach(release, create);
            follow(release);
        }

        if ((!releasing && wasReleasing) || (input.releasing && input.restartPulse))
            pulseTick = 0;
        if (pulseTick != -1) {
            attach(release, create);
            const auto alpha = static_cast<uint8_t>(255 - 25 * pulseTick);
            effects.Apply(release, SlipstreamCommand::SetColor, alpha);
            follow(release);
            ++pulseTick;
        }
        if (pulseTick >= 10) {
            if (effects.Allocated(release) && effects.Active(release))
                effects.Apply(release, SlipstreamCommand::Kill);
            pulseTick = -1;
        }
        wasReleasing = releasing;
    }
};

}
