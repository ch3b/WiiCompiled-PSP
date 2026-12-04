#pragma once

#include "item-fused-math.h"

#include "kart-item-owner.h"
#include "shell-direction.h"
#include "trail-params.h"
#include "triple-shell-orbit.h"

#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/system/RaceConfig.hh>

namespace KartItem {

struct ShellOwner {
    Banana::TrailFrame frame;
    Banana::LaunchOwner launch;
    Banana::DirectionOwner direction;
    Banana::Vector kartMoveUp;
    ShellOrbitFrame orbit;
    float stickY;
    bool buttonHeld, releaseAllowed, stickyRoad, groundContact;
};

class ShellOwnerState {
public:
    ShellOwner Sample(const Kinoko::Kart::KartObject& kart)
    {
        using Kinoko::Kart::eStatus;
        using Banana::operator+;
        using Banana::operator*;
        const auto vector = [](const Kinoko::EGG::Vector3f& value) -> Banana::Vector {
            return {value.x, value.y, value.z};
        };
        const auto& status = kart.status();
        const auto& stats = kart.param()->stats();
        const auto& input = kart.inputs()->currentState();
        const bool reset = status.onBit(eStatus::InAction, eStatus::ZipperTrick, eStatus::TrickRot);
        const auto up = vector(kart.move()->smoothedUp());
        const auto bodyForward = vector(kart.bodyForward());
        const auto chosenUp = reset ? vector(kart.bodyUp()) : up;
        const auto center = vector(kart.pos());
        const auto axes = Banana::ItemOwnerBasis(sampled_ ?
            Banana::InterpolateTrail(ownerUp_, chosenUp, .2f) : chosenUp, bodyForward);
        const float scale = kart.scale().z;
        const auto anchor = center + axes.forward * (stats.itemUnk17c * scale);
        const auto motion = sampled_ ? anchor + previousAnchor_ * -1.f : Banana::Vector{};
        const auto centerDelta = sampled_ ? center + previousCenter_ * -1.f : Banana::Vector{};
        previousAnchor_ = anchor;
        previousCenter_ = center;
        ownerUp_ = axes.up;
        sampled_ = true;

        stickX_ += std::clamp(input.stick.x - stickX_, -.06666667f, .06666667f);
        float movePitch = Banana::NormalizeTrail(centerDelta, {}).y;
        if (status.onBit(eStatus::AirtimeOver20)) movePitch = std::clamp(movePitch, -.85f, .85f);
        const float posePitch = reset ? 0.f : bodyForward.y;
        const float speedRatio = kart.speedRatioCapped();
        const float desiredPitch = (posePitch + speedRatio * (movePitch - posePitch)) * .9f;
        pitch_ += .05f * (desiredPitch - pitch_);

        const auto velocity = vector(kart.velocity());
        const bool movingForward = reset || (KartItem::FusedMultiplyAdd(axes.forward.x, velocity.x, axes.forward.y * velocity.y) +
                                             axes.forward.z * velocity.z > 0.f);
        const bool stickyRoad = status.onBit(eStatus::StickyRoad);
        const auto dims = Banana::ReadTrailDimensions(stats);
        const float hop = kart.move()->hopPosY();
        const float baseSpeed = stats.speed *
            Kinoko::System::RaceConfig::Instance()->raceScenario().engineSpeedFactor;
        const bool releaseAllowed = status.offBit(eStatus::InAction, eStatus::TriggerRespawn,
            eStatus::BeforeRespawn, eStatus::InRespawn, eStatus::InCannon, eStatus::Burnout);
        return {
            {anchor, axes.forward, axes.up, motion, {}, dims.rearExtent, dims.verticalExtent,
             scale, kart.scale().y, 0.f, hop, 0, 1, status.onBit(eStatus::InCannon),
             stickyRoad, reset, status.onBit(eStatus::GroundStart)},
            {center, axes.up, axes.forward, motion, kart.speed(), speedRatio, hop},
            {axes.lateral, stickX_, baseSpeed, pitch_, movingForward},
            up,
            {anchor, axes.lateral, axes.up, axes.forward, stats.itemUnk174, stats.itemUnk170,
             kart.scale().x, scale, kart.scale().y, stats.itemUnk17c, hop, 0.f, kart.speed(),
             status.onBit(eStatus::InAction), status.onBit(eStatus::ZipperTrick, eStatus::TrickRot)},
            input.stick.y, input.item(), releaseAllowed, stickyRoad,
            status.onBit(eStatus::HalfPipeRamp, eStatus::OverZipper),
        };
    }

private:
    Banana::Vector previousAnchor_{}, previousCenter_{}, ownerUp_{};
    float stickX_ = 0.f, pitch_ = 0.f;
    bool sampled_ = false;
};

}
