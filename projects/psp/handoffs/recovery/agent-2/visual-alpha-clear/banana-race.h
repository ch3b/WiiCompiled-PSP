#pragma once

#include "../item-runtime/trail-course.h"
#include "banana-visual.h"
#include "../item-runtime/trail-params.h"
#include "../flight-reference/road-landing/native-course/advance.h"
#include "../flight-reference/placement/banana-placement.h"
#include "race-log.h"

#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/system/KPadDirector.hh>
#include <game/system/RaceConfig.hh>
#include <game/system/RaceManager.hh>

namespace Banana {
class RaceActors {
    using KartObject = Kinoko::Kart::KartObject;
    using Status = Kinoko::Kart::eStatus;

    enum class StatusActor { Empty, Tethered, Airborne, Placed };

    struct Actor {
        StatusActor status{};
        unsigned racer{}, age{}, flags{};
        uint16_t directionFlags{};
        bool buttonHeld{};
        TrailMotion tether{};
        Landing landing{};
        Launch launch{};
        Vector ownerUp{}, ownerAnchor{};
        TrailDimensions dimensions{};
    };

    struct Owner {
        Vector center, inputUp, forward, velocity;
        float speed{}, cappedRatio{}, hop{}, scaleY{}, totalScale{};
        bool resetBlend{}, zeroDelta{}, stripForward{}, groundStart{};
    };

    static Vector FromKart(Kinoko::EGG::Vector3f vector)
    {
        return {vector.x,vector.y,vector.z};
    }

    static TrailBasis OwnerBasis(Vector up, Vector forward)
    {
        const auto unitUp = up * Kinoko::EGG::Mathf::frsqrt(LaunchLengthSquared(up));
        auto lateral = TrailCross(unitUp,forward);
        lateral = lateral * Kinoko::EGG::Mathf::frsqrt(LaunchLengthSquared(lateral));
        return {lateral,unitUp,TrailCross(lateral,unitUp)};
    }

    struct Control {
        Vector previousCenter{};
        float stickX{}, pitch{};
        bool sampled{};
    };

    static Owner Read(const KartObject& kart)
    {
        const bool reset = kart.status().onBit(Status::InAction,Status::ZipperTrick,Status::TrickRot);
        return {FromKart(kart.pos()),FromKart(reset ? kart.bodyUp() : kart.move()->smoothedUp()),
                FromKart(kart.bodyForward()),FromKart(kart.velocity()),kart.speed(),kart.speedRatioCapped(),
                kart.move()->hopPosY(),kart.scale().y,kart.scale().z,reset,
                kart.status().onBit(Status::InCannon),kart.status().onBit(Status::StickyRoad),
                kart.status().onBit(Status::GroundStart)};
    }

public:
    void LoadSine(const SineTable& sine) { sine_ = sine; }

    bool Attach(const KartObject& kart, unsigned racer, unsigned raceMs)
    {
        if (Tethered(racer)) return false;
        auto actor = std::find_if(actors_.begin(),actors_.end(),[](const auto& value) {
            return value.status == StatusActor::Empty;
        });
        if (actor == actors_.end()) return false;
        const auto owner = Read(kart);
        const auto directions = OwnerBasis(owner.inputUp,owner.forward);
        *actor = {};
        actor->status = StatusActor::Tethered;
        actor->racer = racer;
        actor->flags = 0x02000001u;
        actor->buttonHeld = true;
        actor->ownerUp = directions.up;
        actor->dimensions = ReadTrailDimensions(kart.param()->stats());
        actor->ownerAnchor = owner.center + directions.rear * (kart.param()->stats().itemUnk17c * owner.totalScale);
        actor->tether.trail = PrepareTrail(actor->ownerAnchor,directions.rear,directions.up,
            actor->dimensions.rearExtent,actor->dimensions.verticalExtent,owner.totalScale,owner.scaleY,31.f,2);
        actor->directionFlags = UpdateDirectionFlags(0,kart.inputs()->currentState().stick.y);
        RaceLog("item-banana-attach racer=%u actor=%u race_ms=%u\n",
                racer,unsigned(actor-actors_.begin()),raceMs);
        return true;
    }

    bool Tethered(unsigned racer) const
    {
        return std::any_of(actors_.begin(),actors_.end(),[=](const auto& value) {
            return value.status == StatusActor::Tethered && value.racer == racer;
        });
    }

    unsigned Models(std::span<BananaVisual::Instance> output) const
    {
        const auto psp = [](Vector v, float scale) {
            return ScePspFVector3{v.x*scale,v.y*scale,v.z*scale};
        };
        unsigned count=0;
        for (const auto& actor : actors_) {
            if (actor.status==StatusActor::Empty || count==output.size()) continue;
            const bool tethered = actor.status==StatusActor::Tethered;
            const auto center = tethered ? actor.tether.trail.center : actor.launch.flight.position;
            auto basis = actor.tether.trail.basis;
            if (actor.status==StatusActor::Placed)
                basis = BuildTrailBasis(actor.landing.modelUp,basis.rear);
            output[count++]= {psp(center,.01f),psp(basis.right,1.f),psp(basis.up,1.f),psp(basis.rear,1.f),
                             tethered ? 1.f : actor.launch.scale};
        }
        return count;
    }

    unsigned ActiveCount() const
    {
        return std::count_if(actors_.begin(),actors_.end(),[](const auto& actor) {
            return actor.status != StatusActor::Empty;
        });
    }

    void StepOwner(const KartObject& kart, unsigned racer, unsigned raceMs)
    {
        const auto owner = Read(kart);
        const auto& input = kart.inputs()->currentState();
        auto& control = controls_[racer];
        Vector centerDelta{};
        if (control.sampled) {
            centerDelta = {owner.center.x - control.previousCenter.x,
                           owner.center.y - control.previousCenter.y,
                           owner.center.z - control.previousCenter.z};
        }
        control.previousCenter = owner.center;
        control.sampled = true;
        control.stickX += std::clamp(input.stick.x - control.stickX,-.06666667f,.06666667f);
        float movePitch = NormalizeTrail(centerDelta,{}).y;
        if (kart.status().onBit(Status::AirtimeOver20)) movePitch = std::clamp(movePitch,-.85f,.85f);
        const float posePitch = owner.resetBlend ? 0.f : owner.forward.y;
        const float desiredPitch = (posePitch + owner.cappedRatio * (movePitch - posePitch)) * .9f;
        control.pitch += .05f * (desiredPitch - control.pitch);

        auto actor = std::find_if(actors_.begin(),actors_.end(),[=](const auto& value) {
            return value.status == StatusActor::Tethered && value.racer == racer;
        });
        if (actor == actors_.end()) return;
        const auto edges = ReadItemButton(actor->buttonHeld,input.item());
        actor->buttonHeld = edges.held;
        actor->directionFlags = UpdateDirectionFlags(actor->directionFlags,input.stick.y);
        const auto axes = OwnerBasis(InterpolateTrail(actor->ownerUp,owner.inputUp,.2f),owner.forward);
        actor->ownerUp = axes.up;
        const Vector anchor = owner.center + axes.rear * (kart.param()->stats().itemUnk17c * owner.totalScale);
        const auto priorAnchor = actor->ownerAnchor;
        actor->ownerAnchor = anchor;
        const Vector motion{anchor.x-priorAnchor.x,anchor.y-priorAnchor.y,anchor.z-priorAnchor.z};
        const auto previous = actor->tether.trail.center;
        AdvanceTrail(actor->tether,{anchor,axes.rear,axes.up,motion,previous,
            actor->dimensions.rearExtent,actor->dimensions.verticalExtent,owner.totalScale,owner.scaleY,31.f,
            owner.hop,2,1,owner.zeroDelta,owner.stripForward,owner.resetBlend,owner.groundStart},QueryTrailCourse);

        const bool acceptedRelease = edges.released &&
            kart.status().offBit(Status::InAction,Status::TriggerRespawn,Status::BeforeRespawn,
                                 Status::InRespawn,Status::InCannon,Status::Burnout);
        if (SelectTrailRelease(false,acceptedRelease,true,false,false) != TrailRelease::Input) return;
        const bool forward = (actor->directionFlags & 0x10) != 0;
        const float projected = std::fma(axes.rear.x,owner.velocity.x,axes.rear.y * owner.velocity.y) +
                                axes.rear.z * owner.velocity.z;
        const float baseSpeed = Kinoko::System::RaceConfig::Instance()->raceScenario().engineSpeedFactor *
                                kart.param()->stats().speed;
        const DirectionOwner direction{axes.right,control.stickX,baseSpeed,control.pitch,projected > 0.f || owner.resetBlend};
        const LaunchOwner launchOwner{owner.center,axes.up,axes.rear,motion,owner.speed,owner.cappedRatio,owner.hop};
        actor->launch = {{actor->tether.trail.center,{}},1.f,actor->flags & ~1u};
        auto& rng = Kinoko::System::RaceManager::Instance()->random();
        const auto sample = [&](float limit) { return rng.getF32(limit); };
        const bool keepsFlightMode = SetInitialLaunch(actor->launch,launchOwner,forward,
            [&](bool ahead,float speed,float multiplier,float cap) {
                return ResolveLaunchDirection(launchOwner,direction,ahead,speed,multiplier,cap);
            },sample);
        if (!keepsFlightMode) actor->launch.flags &= ~0x02000000u;
        actor->status = StatusActor::Airborne;
        actor->landing = {0.f,actor->tether.trail.basis.up,false,false};
        RaceLog("item-banana-release racer=%u actor=%u race_ms=%u forward=%u vx=%.3f vy=%.3f vz=%.3f\n",
                racer,unsigned(actor-actors_.begin()),raceMs,unsigned(forward),double(actor->launch.flight.velocity.x),
                double(actor->launch.flight.velocity.y),double(actor->launch.flight.velocity.z));
    }

    void StepActors(unsigned raceMs)
    {
        for (auto& actor : actors_) {
            if (actor.status != StatusActor::Airborne) continue;
            ++actor.age;
            const bool flightMode = actor.launch.flags & 0x02000000u;
            auto& flight = actor.launch.flight;
            uint32_t surface = 0;
            const auto result = AdvanceRoad(flight,actor.landing,flight.position,31.f,
                flightMode ? ThrownFlight : DroppedFlight,actor.age,0,false,sine_,&surface);
            if (result == RoadStep::Landed) {
                const auto placement = Place(flight,actor.landing.modelUp,31.f,flightMode,surface);
                actor.status = StatusActor::Placed;
                RaceLog("item-banana-land racer=%u actor=%u race_ms=%u age=%u surface=%x support=%.3f\n",
                        actor.racer,unsigned(&actor-actors_.data()),raceMs,actor.age,unsigned(surface),
                        double(placement.supportPoint.y));
            }
        }
    }

private:
    std::array<Actor,16> actors_{};
    std::array<Control,12> controls_{};
    SineTable sine_{};
};
}
