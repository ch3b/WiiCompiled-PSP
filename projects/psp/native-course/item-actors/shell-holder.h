#pragma once

#include "shell-actor.h"
#include "item-model.h"
#include "kart-item-contact.h"
#include "shell-tether.h"
#include "shock-tether-drop.h"
#include "triple-shell-orbit.h"

#include <array>

namespace KartItem {

class ShellHolder {
public:
    bool Attach(unsigned objectId, unsigned racer, const Banana::TrailFrame& frame, float stickY)
    {
        if (objectId >= pools_.size() || racer >= tethered_.size() || Tethered(racer)) return false;
        auto& holder = tethered_[racer];
        if (!Reserve(holder, objectId, racer, 1)) return false;
        pools_[objectId][holder.slots[0]].tether.Attach(objectId, frame, stickY);
        return true;
    }

    bool AttachTriple(unsigned objectId, unsigned racer, ShellOrbitFrame frame, float stickY)
    {
        if (objectId >= pools_.size() || racer >= tethered_.size() || Tethered(racer)) return false;
        auto& holder = tethered_[racer];
        if (!Reserve(holder, objectId, racer, 3)) return false;
        holder.spinning = true;
        holder.directionFlags = Banana::UpdateDirectionFlags(0, stickY);
        frame.itemRadius = PspItemSource::ObjectShapes[objectId].courseRadius;
        auto objects = std::span(holder.orbitObjects).first(holder.count);
        holder.orbit.Prepare(frame, objects);
        PositionOrbit(holder, frame);
        return true;
    }

    template <class Release>
    void TickOwner(unsigned racer, const Banana::TrailFrame& frame, float stickY, bool itemHeld,
                   bool releaseAllowed, ShellOrbitFrame orbit, bool acceptedPress, Release release)
    {
        auto& holder = tethered_[racer];
        if (!holder.count) return;
        auto& entry = pools_[holder.objectId][holder.slots[holder.count - 1]];
        if (holder.spinning) {
            orbit.itemRadius = PspItemSource::ObjectShapes[holder.objectId].courseRadius;
            holder.directionFlags = Banana::UpdateDirectionFlags(holder.directionFlags, stickY);
            holder.orbit.Advance(orbit);
            PositionOrbit(holder, orbit);
            if (!acceptedPress || !releaseAllowed) return;
        } else {
            const auto result = entry.tether.Tick(frame, stickY, itemHeld, releaseAllowed);
            if (result == Banana::TrailRelease::Keep) return;
        }
        --holder.count;
        release(entry.actor, entry.tether);
        entry.phase = Phase::Launched;
        if (!holder.count) holder = {};
    }

    bool Tethered(unsigned racer) const { return tethered_[racer].count != 0; }
    unsigned HeldCount(unsigned racer) const { return tethered_[racer].count; }

    void DropAfterShock(unsigned racer, Banana::Vector kartPosition, Banana::Vector kartMotion,
                        Banana::Vector up)
    {
        auto& holder = tethered_[racer];
        const unsigned count = holder.count--;
        auto& entry = pools_[holder.objectId][holder.slots[holder.count]];
        const auto& trail = entry.tether.motion.trail;
        GreenShell::LaunchState launch{};
        launch.flight.position = trail.center;
        launch.flight.velocity = ShockDropVelocity(entry.actor.movement.flight.velocity, trail.center,
            kartPosition, kartMotion, up, count, PspItemSource::ObjectShapes[holder.objectId].shockDropLift);
        launch.scale = 1.f;
        launch.flags = ContactOwnerProtected | 0x02008004u;
        InstallStraightShellLaunch(entry.actor, launch, trail.basis.up, false);
        entry.phase = Phase::Launched;
        if (!holder.count) holder = {};
    }

    void RemoveTether(unsigned racer)
    {
        auto& holder = tethered_[racer];
        if (!holder.count) return;
        for (unsigned index = 0; index < holder.count; ++index)
            pools_[holder.objectId][holder.slots[index]].phase = Phase::Free;
        holder = {};
    }

    template<class Overlaps>
    unsigned DetachDamageContacts(unsigned racer, unsigned attacker, Overlaps overlaps)
    {
        auto& group = tethered_[racer];
        auto& pool = pools_[group.objectId];
        unsigned kept = 0, detached = 0;
        for (unsigned item = 0; item < group.count; ++item) {
            auto& entry = pool[group.slots[item]];
            const auto& trail = entry.tether.motion.trail;
            const ContactActor contact{
                trail.center, PspItemSource::ObjectShapes[group.objectId].activeOuterRadius,
                ContactOwnerProtected | 1u, 0, uint8_t(racer), true,
            };
            if (!overlaps(contact, attacker)) {
                group.slots[kept] = group.slots[item];
                group.orbitObjects[kept] = group.orbitObjects[item];
                ++kept;
                continue;
            }

            // 807961F0 registers the released actor. A loss through
            // PlayerObj skips both input launch handlers for the shells.
            GreenShell::LaunchState launch{};
            launch.flight.position = trail.center;
            launch.scale = 1.f;
            launch.flags = ContactOwnerProtected | 0x02000002u;
            InstallStraightShellLaunch(entry.actor, launch, trail.basis.up, false);
            entry.phase = Phase::Launched;
            ++detached;
        }
        group.count = kept;
        if (!kept) group = {};
        return detached;
    }

    template <class Step>
    void TickLaunched(Step step)
    {
        for (auto& pool : pools_) {
            for (unsigned index = 0; index < pool.size(); ++index) {
                auto& entry = pool[index];
                if (entry.phase != Phase::Launched) continue;
                if (step(entry.actor, entry.owner, index) != ShellFlightResult::Continue)
                    entry.phase = Phase::Free;
            }
        }
    }

    bool HasLaunchedContacts() const
    {
        for (const auto& pool : pools_)
            if (std::any_of(pool.begin(), pool.end(), [](const auto& entry) {
                return entry.phase == Phase::Launched && !(entry.actor.movement.wall.flags & 0xc0u);
            })) return true;
        return false;
    }

    // Local item contact latches removal for the following Obj update.
    template <class CheckContact, class ApplyHit>
    void ResolveLaunchedContacts(unsigned target, CheckContact checkContact, ApplyHit applyHit)
    {
        for (auto& pool : pools_) {
            for (auto& entry : pool) {
                if (entry.phase != Phase::Launched) continue;
                auto& actor = entry.actor;
                auto& wall = actor.movement.wall;
                if (wall.flags & 0xc0u) continue;
                const float radius = PspItemSource::ObjectShapes[actor.objectId].releasedOuterRadius;
                const ContactActor contact{actor.movement.flight.position, radius * actor.launch.scale,
                                           wall.flags, 0, uint8_t(entry.owner), true};
                if (checkContact(contact, target) && ScheduleLocalContactRemoval(wall.flags, wall.updateFlags))
                    applyHit(actor.objectId, entry.owner, AwardsContactMerit(contact.flags, entry.owner, target));
            }
        }
    }

    unsigned Models(std::span<Model> output) const
    {
        auto next = output.begin();
        const auto psp = [](Banana::Vector v, float scale) -> ScePspFVector3 {
            return {v.x * scale, v.y * scale, v.z * scale};
        };
        const auto direction = [](const Kinoko::EGG::Quatf& rotation, Kinoko::EGG::Vector3f axis) {
            const auto p = rotation.rotateVector(axis);
            return Banana::Vector{p.x, p.y, p.z};
        };
        for (const auto& pool : pools_) {
            for (const auto& entry : pool) {
                if (next == output.end()) return unsigned(next - output.begin());
                if (entry.phase == Phase::Free) continue;
                const auto& actor = entry.actor;
                auto basis = entry.tether.motion.trail.basis;
                auto position = entry.tether.motion.trail.center;
                float scale = 1.f;
                if (entry.phase == Phase::Launched) {
                    const auto& rotation = actor.modelRotation;
                    basis = {direction(rotation, Kinoko::EGG::Vector3f::ex),
                             direction(rotation, Kinoko::EGG::Vector3f::ey),
                             direction(rotation, Kinoko::EGG::Vector3f::ez)};
                    position = actor.movement.flight.position;
                    scale = actor.launch.scale;
                }
                *next++ = {actor.objectId, psp(position, .01f), psp(basis.right, 1.f),
                           psp(basis.up, 1.f), psp(basis.rear, 1.f), scale};
            }
        }
        return unsigned(next - output.begin());
    }

    unsigned ActiveCount(unsigned objectId) const
    {
        return std::count_if(pools_[objectId].begin(), pools_[objectId].end(),
                             [](const auto& entry) { return entry.phase != Phase::Free; });
    }

private:
    enum class Phase { Free, Tethered, Launched };
    struct Entry {
        ShellActor actor{};
        ShellTether tether{};
        Phase phase = Phase::Free;
        unsigned owner = 0;
    };

    // Object limits installed by the source holder initialization.
    static constexpr std::array<unsigned, 2> ObjectLimit{12, 8};
    std::array<std::array<Entry, ObjectLimit[0]>, ObjectLimit.size()> pools_{};
    struct TetherGroup {
        unsigned objectId = 0, count = 0;
        std::array<unsigned, 3> slots{};
        bool spinning = false;
        uint16_t directionFlags = 0;
        TripleShellOrbit orbit;
        std::array<ShellOrbitObject, 3> orbitObjects{};
    };
    std::array<TetherGroup, 12> tethered_{};

    bool Reserve(TetherGroup& group, unsigned objectId, unsigned racer, unsigned wanted)
    {
        auto& pool = pools_[objectId];
        for (unsigned index = 0; index < ObjectLimit[objectId] && group.count < wanted; ++index) {
            if (pool[index].phase == Phase::Free) group.slots[group.count++] = index;
        }
        if (group.count != wanted) {
            group = {};
            return false;
        }
        group.objectId = objectId;
        for (unsigned index = 0; index < group.count; ++index) {
            auto& entry = pool[group.slots[index]];
            entry = {};
            entry.owner = racer;
            entry.actor.objectId = objectId;
            entry.phase = Phase::Tethered;
        }
        return true;
    }

    void PositionOrbit(TetherGroup& group, const ShellOrbitFrame& frame)
    {
        group.orbit.Position(frame, std::span(group.orbitObjects).first(group.count),
            [](auto current, auto previous, float radius, auto& correction) {
                return Banana::QueryTrailCourse(current, previous, radius, Banana::TrailCourseMask, correction);
            });
        const auto basis = group.orbit.Basis(frame);
        for (unsigned index = 0; index < group.count; ++index) {
            auto& tether = pools_[group.objectId][group.slots[index]].tether;
            tether.motion.trail.center = group.orbitObjects[index].center;
            tether.motion.trail.basis = basis;
            tether.directionFlags = group.directionFlags;
        }
    }

};

}
