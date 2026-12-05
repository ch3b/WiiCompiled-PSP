#pragma once

#include "trail-course.h"
#include "trail-params.h"
#include "banana-course.h"
#include "banana-placement.h"
#include "item-source-data.h"
#include "item-model.h"
#include "shock-tether-drop.h"
#include "kart-item-contact.h"
#include "triple-banana-trail.h"
#include "../race-log.h"

#include <bit>
#include <cstdio>

#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/system/KPadDirector.hh>
#include <game/system/RaceConfig.hh>
#include <game/system/RaceManager.hh>

namespace Banana {
class RaceActors {
    static constexpr unsigned ObjectId = 2;
    static constexpr auto Shape = PspItemSource::ObjectShapes[ObjectId];
    static constexpr float CourseRadius = Shape.courseRadius;
    using KartObject = Kinoko::Kart::KartObject;
    using Status = Kinoko::Kart::eStatus;

    enum class StatusActor { Empty, Tethered, Airborne, Placed };

    struct Actor {
        StatusActor status{};
        unsigned racer{}, age{}, flags{};
        uint32_t contactUpdateFlags{};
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
    using SoundCallback = void (*)(void*, unsigned, unsigned, const Vector*);
    void BindSound(void* context, SoundCallback callback)
    {
        soundContext_ = context;
        sound_ = callback;
    }

    bool LoadSine()
    {
        auto* file = std::fopen("item-sine.bin", "rb");
        if (!file) return false;
        bool valid = true;
        for (auto& row : sine_) {
            for (float* entry : {&row.sine, &row.cosine, &row.sineDelta, &row.cosineDelta}) {
                uint8_t bytes[4]{};
                valid = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes) && valid;
                *entry = std::bit_cast<float>((uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
                                             (uint32_t(bytes[2]) << 8) | uint32_t(bytes[3]));
            }
        }
        valid = valid && std::fgetc(file) == EOF;
        std::fclose(file);
        return valid;
    }

    const SineTable& ItemSineTable() const { return sine_; }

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
            actor->dimensions.rearExtent,actor->dimensions.verticalExtent,owner.totalScale,owner.scaleY,CourseRadius,2);
        actor->directionFlags = UpdateDirectionFlags(0,kart.inputs()->currentState().stick.y);
        RaceLog("item-banana-attach racer=%u actor=%u race_ms=%u\n",
                racer,unsigned(actor-actors_.data()),raceMs);
        return true;
    }

    bool AttachTriple(const KartObject& kart, unsigned racer, unsigned raceMs)
    {
        auto& chain = triple_[racer];
        if (Tethered(racer) || ActiveCount() + chain.indices.size() > actors_.size()) return false;
        const auto owner = Read(kart);
        const auto axes = OwnerBasis(owner.inputUp, owner.forward);
        const auto dimensions = ReadTrailDimensions(kart.param()->stats());
        const auto anchor = owner.center + axes.rear * (kart.param()->stats().itemUnk17c * owner.totalScale);
        chain.trail.Prepare({anchor, axes.rear, axes.up, {}, {}, dimensions.rearExtent,
            dimensions.verticalExtent, owner.totalScale, owner.scaleY, CourseRadius,
            owner.hop, ObjectId, 3, owner.zeroDelta, owner.stripForward, owner.resetBlend, owner.groundStart},
            CourseRadius);
        chain.count = 0;
        for (unsigned index = 0; index < actors_.size() && chain.count < chain.indices.size(); ++index) {
            auto& actor = actors_[index];
            if (actor.status != StatusActor::Empty) continue;
            actor = {};
            actor.status = StatusActor::Tethered;
            actor.racer = racer;
            actor.flags = 0x02000001u;
            actor.buttonHeld = true;
            actor.ownerUp = axes.up;
            actor.ownerAnchor = anchor;
            actor.dimensions = dimensions;
            actor.directionFlags = UpdateDirectionFlags(0, kart.inputs()->currentState().stick.y);
            actor.tether = chain.trail.actors[chain.count];
            chain.indices[chain.count++] = index;
        }
        RaceLog("item-triple-banana-attach racer=%u count=%u race_ms=%u\n", racer, chain.count, raceMs);
        return true;
    }

    unsigned TripleCount(unsigned racer) const { return triple_[racer].count; }

    unsigned HeldCount(unsigned racer) const
    {
        return std::count_if(actors_.begin(), actors_.end(), [=](const auto& value) {
            return value.status == StatusActor::Tethered && value.racer == racer;
        });
    }

    bool Tethered(unsigned racer) const
    {
        return std::any_of(actors_.begin(), actors_.end(), [=](const auto& value) {
            return value.status == StatusActor::Tethered && value.racer == racer;
        });
    }

    void DropAfterShock(unsigned racer, const KartObject& kart, unsigned count)
    {
        auto& chain = triple_[racer];
        auto* actor = chain.count ? &actors_[chain.indices[--chain.count]] :
            &*std::find_if(actors_.begin(), actors_.end(), [=](const auto& value) {
                return value.status == StatusActor::Tethered && value.racer == racer;
            });
        const auto& trail = actor->tether.trail;
        const unsigned flags = ((actor->flags & ~1u) | 0x8004u) & ~0x3800u;
        actor->launch = {{trail.center, KartItem::ShockDropVelocity(actor->launch.flight.velocity,
            trail.center, FromKart(kart.pos()), FromKart(kart.velocity()), FromKart(kart.bodyUp()),
            count, Shape.shockDropLift)}, 1.f, flags};
        actor->age = 0;
        actor->status = StatusActor::Airborne;
        actor->landing = {0.f, trail.basis.up, false, false};
    }

    template<class Overlaps>
    unsigned DetachDamageContacts(unsigned racer, unsigned attacker, Overlaps overlaps)
    {
        auto& chain = triple_[racer];
        unsigned detached = 0;
        for (auto& actor : actors_) {
            if (actor.status != StatusActor::Tethered || actor.racer != racer) continue;
            const auto& trail = actor.tether.trail;
            const KartItem::ContactActor contact{trail.center, Shape.activeOuterRadius,
                actor.flags, 0, uint8_t(racer), true};
            if (!overlaps(contact, attacker)) continue;

            // PlayerObj detach (80793164/80793F74) keeps the object in
            // play. RegisterEntity switches from held to released radius.
            const auto actorIndex = unsigned(&actor - actors_.data());
            const auto first = chain.indices.begin();
            const auto last = first + chain.count;
            const auto link = std::find(first, last, actorIndex);
            if (link != last) {
                std::move(link + 1, last, link);
                --chain.count;
            }
            actor.launch = {{trail.center, {}}, 1.f, (actor.flags & ~1u) | 0x02000002u};
            actor.age = 0;
            actor.status = StatusActor::Airborne;
            actor.landing = {0.f, trail.basis.up, false, false};
            ++detached;
        }
        return detached;
    }

    unsigned Models(std::span<KartItem::Model> output) const
    {
        auto next = output.begin();
        const auto psp = [](Vector v, float scale) -> ScePspFVector3 {
            return {v.x * scale, v.y * scale, v.z * scale};
        };
        for (const auto& actor : actors_) {
            if (next == output.end()) break;
            if (actor.status == StatusActor::Empty) continue;
            const bool tethered = actor.status == StatusActor::Tethered;
            const auto position = tethered ? actor.tether.trail.center : actor.launch.flight.position;
            auto basis = actor.tether.trail.basis;
            if (actor.status == StatusActor::Placed)
                basis = BuildTrailBasis(actor.landing.modelUp, basis.rear);
            *next++ = {ObjectId, psp(position, .01f), psp(basis.right, 1.f), psp(basis.up, 1.f),
                       psp(basis.rear, 1.f), tethered ? 1.f : actor.launch.scale};
        }
        return unsigned(next - output.begin());
    }

    unsigned ActiveCount() const
    {
        return std::count_if(actors_.begin(),actors_.end(),[](const auto& actor) {
            return actor.status != StatusActor::Empty;
        });
    }

    void StepOwner(const KartObject& kart, unsigned racer, unsigned raceMs, bool acceptedPress = false,
                   bool releaseAllowed = true)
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

        auto& chain = triple_[racer];
        auto found = std::find_if(actors_.begin(), actors_.end(), [=](const auto& value) {
            return value.status == StatusActor::Tethered && value.racer == racer;
        });
        if (found == actors_.end()) return;
        auto* actor = chain.count ? &actors_[chain.indices[0]] : &*found;
        if (chain.count && kart.status().onBit(Status::InRespawn)) {
            for (unsigned i = 0; i < chain.count; ++i) actors_[chain.indices[i]] = {};
            chain.count = 0;
            return;
        }
        const auto edges = ReadItemButton(actor->buttonHeld, input.item());
        actor->buttonHeld = edges.held;
        actor->directionFlags = UpdateDirectionFlags(actor->directionFlags, input.stick.y);
        const auto axes = OwnerBasis(InterpolateTrail(actor->ownerUp, owner.inputUp, .2f), owner.forward);
        actor->ownerUp = axes.up;
        const Vector anchor = owner.center + axes.rear * (kart.param()->stats().itemUnk17c * owner.totalScale);
        const auto priorAnchor = actor->ownerAnchor;
        actor->ownerAnchor = anchor;
        const Vector motion{anchor.x-priorAnchor.x, anchor.y-priorAnchor.y, anchor.z-priorAnchor.z};
        const auto previous = actor->tether.trail.center;
        AdvanceTrail(actor->tether, {anchor, axes.rear, axes.up, motion, previous,
            actor->dimensions.rearExtent, actor->dimensions.verticalExtent, owner.totalScale, owner.scaleY,
            CourseRadius, owner.hop, ObjectId, std::max(1u, chain.count),
            owner.zeroDelta, owner.stripForward, owner.resetBlend, owner.groundStart}, QueryTrailCourse);
        if (chain.count) {
            const auto direction = actor->tether.trail.rear;
            chain.trail.actors[0] = actor->tether;
            for (unsigned link = 1; link < chain.count; ++link) {
                auto& follower = actors_[chain.indices[link]];
                const auto prior = chain.trail.actors[link - 1].trail.anchor;
                const auto nominal = prior + direction * (35.f * owner.totalScale);
                chain.trail.FitLink({nominal, prior, anchor, direction, axes.up, motion, direction,
                    follower.tether.trail.center, owner.totalScale, follower.dimensions.rearExtent,
                    CourseRadius + follower.dimensions.verticalExtent * owner.scaleY, CourseRadius,
                    link + 1, owner.speed > 0.f}, QueryTrailCourse);
                follower.tether = chain.trail.actors[link];
                follower.directionFlags = actor->directionFlags;
            }
            if (!acceptedPress) return;
            actor = &actors_[chain.indices[chain.count - 1]];
        }

        const bool acceptedRelease = releaseAllowed && (chain.count ? acceptedPress : edges.released) &&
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
        if (chain.count) --chain.count;
        actor->status = StatusActor::Airborne;
        actor->landing = {0.f,actor->tether.trail.basis.up,false,false};
        if (forward && sound_) sound_(soundContext_, 256, racer, &actor->launch.flight.position); // 807A3BE0
        RaceLog("item-banana-release racer=%u actor=%u race_ms=%u forward=%u vx=%.3f vy=%.3f vz=%.3f\n",
                racer,unsigned(actor-actors_.data()),raceMs,unsigned(forward),double(actor->launch.flight.velocity.x),
                double(actor->launch.flight.velocity.y),double(actor->launch.flight.velocity.z));
    }

    bool HasPlacedContacts() const
    {
        return std::any_of(actors_.begin(), actors_.end(), [](const auto& actor) {
            return actor.status == StatusActor::Placed && !(actor.launch.flags & 0xc0u);
        });
    }

    template <class CheckContact, class Credit, class StartSpin>
    void ResolvePlacedContacts(KartObject& kart, unsigned target, unsigned raceMs,
                               CheckContact checkContact, Credit credit, StartSpin startSpin)
    {
        // The shared item collision dispatch skips status word 4 bit 3.
        const auto ignoreItems = static_cast<Status>(4 * 32 + 3);
        if (kart.status().onBit(ignoreItems)) return;
        for (auto& actor : actors_) {
            if (actor.status != StatusActor::Placed || (actor.launch.flags & 0xc0u)) continue;
            const KartItem::ContactActor contact{
                actor.launch.flight.position, Shape.releasedOuterRadius * actor.launch.scale,
                actor.launch.flags, 0, uint8_t(actor.racer), true,
            };
            if (!checkContact(contact, kart, target) ||
                !KartItem::ScheduleLocalContactRemoval(actor.launch.flags, actor.contactUpdateFlags))
                continue;
            if (sound_) {
                const auto position = FromKart(kart.pos());
                sound_(soundContext_, 271, target, &position); // Kart::Collision::CheckItemCollision.
            }
            RaceLog("item-banana-contact owner=%u target=%u actor=%u race_ms=%u\n",
                    actor.racer, target, unsigned(&actor - actors_.data()), raceMs);
            if (KartItem::AwardsContactMerit(contact.flags, actor.racer, target)) credit(actor.racer);
            // Banana damage 80573178 rejects status word 2 bit 15.
            const auto rejectsBananaSpin = static_cast<Status>(2 * 32 + 15);
            if (kart.status().offBit(rejectsBananaSpin)) startSpin(kart);
        }
    }

    void StepActors(unsigned raceMs)
    {
        for (auto& actor : actors_) {
            if (actor.contactUpdateFlags & 2u) {
                actor = {};
                continue;
            }
            if (actor.status != StatusActor::Airborne && actor.status != StatusActor::Placed) continue;
            ++actor.age;
            actor.launch.flags = KartItem::UpdateContactOwnerProtection(actor.launch.flags, actor.age);
            if (actor.status == StatusActor::Placed) continue;
            const bool flightMode = actor.launch.flags & 0x02000000u;
            auto& flight = actor.launch.flight;
            uint32_t surface = 0;
            const auto result = AdvanceRoad(flight,actor.landing,flight.position,CourseRadius,
                flightMode ? ThrownFlight : DroppedFlight,actor.age,0,false,sine_,&surface);
            if (result == RoadStep::Landed) {
                const auto placement = Place(flight,actor.landing.modelUp,CourseRadius,flightMode,surface);
                actor.status = StatusActor::Placed;
                if (sound_) sound_(soundContext_, 257, actor.racer, &placement.supportPoint); // 807A3E78
                RaceLog("item-banana-land racer=%u actor=%u race_ms=%u age=%u surface=%x support=%.3f\n",
                        actor.racer,unsigned(&actor-actors_.data()),raceMs,actor.age,unsigned(surface),
                        double(placement.supportPoint.y));
            }
        }
    }

private:
    void* soundContext_ = nullptr;
    SoundCallback sound_ = nullptr;

    struct Chain {
        KartItem::TripleBananaTrail trail{};
        std::array<unsigned, 3> indices{};
        unsigned count = 0;
    };
    std::array<Chain, 12> triple_{};
    std::array<Actor,16> actors_{};
    std::array<Control,12> controls_{};
    SineTable sine_{};
};
}
