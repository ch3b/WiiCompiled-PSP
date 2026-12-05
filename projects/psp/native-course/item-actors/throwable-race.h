#pragma once

#include "banana-course.h"
#include "item-model.h"
#include "shock-tether-drop.h"
#include "kart-item-contact.h"
#include "shell-owner.h"
#include "shell-tether.h"
#include "throwable-flight.h"
#include "throwable-release.h"
#include "../race-log.h"

namespace KartItem {

class ThrowableRace {
public:
    static constexpr unsigned FakeBoxObject = 7, BombObject = 9;
    static constexpr unsigned BombBlastVisual = 15;

    bool Attach(unsigned objectId, unsigned racer, const ShellOwner& owner)
    {
        if (Tethered(racer)) return false;
        const unsigned limit = objectId == FakeBoxObject ? 6 : 3;
        if (ActiveCount(objectId) >= limit) return false;
        for (auto& entry : entries_) {
            if (entry.phase != Phase::Free) continue;
            entry = {};
            entry.phase = Phase::Held;
            entry.objectId = objectId;
            entry.owner = racer;
            entry.tether.Attach(objectId, owner.frame, owner.stickY);
            return true;
        }
        return false;
    }

    bool Tethered(unsigned racer) const
    {
        return std::any_of(entries_.begin(), entries_.end(), [racer](const auto& entry) {
            return entry.phase == Phase::Held && entry.owner == racer;
        });
    }

    void DropAfterShock(unsigned racer, Banana::Vector kartPosition, Banana::Vector kartMotion,
                        Banana::Vector up)
    {
        for (auto& entry : entries_) {
            if (entry.phase != Phase::Held || entry.owner != racer) continue;
            const auto& trail = entry.tether.motion.trail;
            uint32_t flags = ContactOwnerProtected | 0x02008004u;
            if (entry.objectId == BombObject) {
                // ObjBomb::OnTetherBreak switches to dropped mode.
                flags &= ~0x02000000u;
                entry.fuse = {270, 0, 0};
                entry.bombWallResponse = 0.f;
            }
            const auto velocity = ShockDropVelocity(entry.launch.flight.velocity, trail.center,
                kartPosition, kartMotion, up, 1, PspItemSource::ObjectShapes[entry.objectId].shockDropLift);
            entry.launch = {{trail.center, velocity}, 1.f, flags, entry.objectId == BombObject ? 1.f : 0.f};
            entry.landing = {entry.launch.releaseMode, trail.basis.up, false, false};
            entry.age = 0;
            entry.phase = Phase::Flying;
            return;
        }
    }

    void RemoveTether(unsigned racer)
    {
        for (auto& entry : entries_) {
            if (entry.phase == Phase::Held && entry.owner == racer) entry.phase = Phase::Free;
        }
    }

    template<class Overlaps>
    unsigned DetachDamageContacts(unsigned racer, unsigned attacker, Overlaps overlaps)
    {
        for (auto& entry : entries_) {
            if (entry.phase != Phase::Held || entry.owner != racer) continue;
            const auto& trail = entry.tether.motion.trail;
            const ContactActor contact{
                trail.center, PspItemSource::ObjectShapes[entry.objectId].activeOuterRadius,
                ContactOwnerProtected | 1u, 0, uint8_t(racer), true,
            };
            if (!overlaps(contact, attacker)) continue;

            uint32_t flags = ContactOwnerProtected | 0x02000002u;
            if (entry.objectId == BombObject) {
                // ObjBomb::OnTetherBreak (807A614C) clears the thrown bit,
                // sets the 270-tick fuse and switches to the dropped mode.
                flags &= ~0x02000000u;
                entry.fuse = {270, 0, 0};
                entry.bombWallResponse = 0.f;
            }
            entry.launch = {{trail.center, {}}, 1.f, flags, entry.objectId == BombObject ? 1.f : 0.f};
            entry.landing = {entry.launch.releaseMode, trail.basis.up, false, false};
            entry.age = 0;
            entry.phase = Phase::Flying;
            return 1;
        }
        return 0;
    }

    template <class SampleNoise, class Released>
    void StepOwner(unsigned racer, const ShellOwner& owner, unsigned raceMs, SampleNoise sampleNoise,
                   Released released)
    {
        for (auto& entry : entries_) {
            if (entry.phase != Phase::Held || entry.owner != racer || entry.contactUpdateFlags) continue;
            if (entry.tether.Tick(owner.frame, owner.stickY, owner.buttonHeld, owner.releaseAllowed) !=
                Banana::TrailRelease::Input) return;
            const auto& trail = entry.tether.motion.trail;
            entry.launch = {{trail.center, {}}, 1.f, ContactOwnerProtected | 0x02000000u};
            auto release = SelectFakeBoxRelease(entry.tether.directionFlags);
            if (entry.objectId == BombObject) {
                const auto bomb = SelectBombRelease(owner.launch.speed, entry.tether.directionFlags);
                release = bomb.throwable;
                entry.bombWallResponse = bomb.droppedWallResponse;
                entry.fuse = {bomb.fuse ? int(bomb.fuse) : 300, 0, 0};
            }
            const auto resolve = [&](bool forward, float speed, float multiplier, float cap) {
                return Banana::ResolveLaunchDirection(owner.launch, owner.direction, forward, speed, multiplier, cap);
            };
            if (!ApplyThrowableRelease(entry.launch, owner.launch, release, resolve, sampleNoise))
                entry.launch.flags &= ~0x02000000u;
            entry.landing = {entry.launch.releaseMode, trail.basis.up, false, false};
            entry.phase = Phase::Flying;
            released();
            RaceLog("item-throwable-release object=%u racer=%u forward=%u race_ms=%u\n",
                    entry.objectId, racer, unsigned(release.forward), raceMs);
            return;
        }
    }

    bool HasContacts() const
    {
        return std::any_of(entries_.begin(), entries_.end(), [](const auto& entry) {
            return entry.phase == Phase::Blast ||
                   (entry.phase != Phase::Free && entry.objectId == FakeBoxObject && !entry.contactUpdateFlags);
        });
    }

    // Normal GP FIB uses the shared hull query and queues local removal
    // after an accepted result from Kart::Collision::HandleFibCollision.
    template <class CheckHull, class HitKart, class Credit>
    void ResolveFakeBoxContacts(unsigned target, CheckHull checkHull, HitKart hitKart, Credit credit)
    {
        for (auto& entry : entries_) {
            if (entry.phase == Phase::Free || entry.objectId != FakeBoxObject || entry.contactUpdateFlags)
                continue;
            constexpr auto shape = PspItemSource::ObjectShapes[FakeBoxObject];
            const bool held = entry.phase == Phase::Held;
            uint32_t flags = held ? ContactOwnerProtected | 1u : entry.launch.flags;
            const ContactActor contact{
                held ? entry.tether.motion.trail.center : entry.launch.flight.position,
                held ? shape.activeOuterRadius : shape.releasedOuterRadius * entry.launch.scale,
                flags, 0, uint8_t(entry.owner), true,
            };
            if (!checkHull(contact, target) || !hitKart(entry.owner)) continue;
            if (ScheduleLocalContactRemoval(flags, entry.contactUpdateFlags)) {
                entry.launch.flags = flags;
                if (AwardsContactMerit(contact.flags, entry.owner, target)) credit(entry.owner);
            }
        }
    }

    template <class CheckHull, class HitKart, class Credit>
    void ResolveBombBlastContacts(unsigned target, CheckHull checkHull, HitKart hitKart, Credit credit)
    {
        for (auto& entry : entries_) {
            if (entry.phase != Phase::Blast || !entry.blast.CanHit(target)) continue;
            constexpr auto shape = PspItemSource::ObjectShapes[BombObject];
            const ContactActor contact{
                entry.launch.flight.position, shape.releasedOuterRadius * entry.blast.scale,
                entry.launch.flags, 0, uint8_t(entry.owner), true,
            };
            if (checkHull(contact, target) && hitKart(entry.owner)) {
                entry.blast.MarkHit(target);
                if (AwardsContactMerit(contact.flags, entry.owner, target)) credit(entry.owner);
            }
        }
    }

    template <class SquaredDistance, class Explosion, class Landed>
    void Step(const Banana::SineTable& sine, SquaredDistance squaredDistance, Explosion explosion, Landed landed)
    {
        for (auto& entry : entries_) {
            if (entry.contactUpdateFlags & 2u) {
                entry = {};
                continue;
            }
            if (entry.phase == Phase::Blast) {
                if (!entry.blast.Advance()) entry = {};
                continue;
            }
            if (entry.phase != Phase::Flying && entry.phase != Phase::Placed) continue;
            ++entry.age;
            auto& launch = entry.launch;
            launch.flags = UpdateContactOwnerProtection(launch.flags, int(entry.age));
            if (entry.phase == Phase::Flying) {
                const auto flight = entry.objectId == BombObject ?
                    BombFlight(launch.flags, entry.bombWallResponse) : FakeBoxFlight(launch.flags);
                auto& motion = launch.flight;
                const float radius = PspItemSource::ObjectShapes[entry.objectId].courseRadius;
                const auto road = Banana::AdvanceRoad(motion, entry.landing, motion.position,
                                                      radius, flight.movement, entry.age, 0, false, sine);
                if (road == Banana::RoadStep::Landed) {
                    entry.phase = Phase::Placed;
                    motion.velocity = {};
                    landed(entry.objectId, entry.owner, motion.position);
                }
            }
            if (entry.objectId != BombObject) continue;
            bool due = false;
            entry.fuse.Advance(launch.flags, [&] { due = entry.fuse.ticks < 0; });
            if (due) {
                explosion(entry.owner, launch.flight.position);
                const auto up = entry.phase == Phase::Placed ? entry.landing.modelUp : entry.tether.motion.trail.basis.up;
                const float lift = PspItemSource::ObjectShapes[BombObject].courseRadius * launch.scale;
                launch.flight.position = launch.flight.position + up * -lift;
                launch.flags &= ~ContactOwnerProtected;
                entry.blast.scale = launch.scale;
                entry.phase = Phase::Blast;
                continue;
            }
            if (BombFuse::UsesFuseEffects(launch.flags, launch.releaseMode)) {
                if (entry.fuse.TracksProximity(launch.flags)) {
                    constexpr float proximityDistance = 36.f * PspItemSource::ObjectShapes[BombObject].releasedOuterRadius;
                    entry.fuse.ApplyProximity(squaredDistance(entry.owner, launch.flight.position),
                                              proximityDistance * proximityDistance, 180);
                }
                entry.fuse.AdvanceFlash();
            }
        }
    }

    unsigned Models(std::span<Model> output) const
    {
        unsigned count = 0;
        const auto psp = [](Banana::Vector p, float scale) -> ScePspFVector3 {
            return {p.x * scale, p.y * scale, p.z * scale};
        };
        for (const auto& entry : entries_) {
            if (count == output.size()) break;
            if (entry.phase == Phase::Free) continue;
            if (entry.phase == Phase::Blast) {
                if (entry.blast.age <= 55) {
                    const auto& trail = entry.tether.motion.trail;
                    output[count++] = {BombBlastVisual, psp(entry.launch.flight.position, .01f),
                        psp(trail.basis.right, 1.f), psp(trail.basis.up, 1.f), psp(trail.basis.rear, 1.f),
                        entry.launch.scale, entry.blast.age};
                }
                continue;
            }
            const auto& trail = entry.tether.motion.trail;
            const bool held = entry.phase == Phase::Held;
            auto basis = trail.basis;
            if (entry.phase == Phase::Placed)
                basis = Banana::BuildTrailBasis(entry.landing.modelUp, basis.rear);
            output[count++] = {
                entry.objectId, psp(held ? trail.center : entry.launch.flight.position, .01f),
                psp(basis.right, 1.f), psp(basis.up, 1.f), psp(basis.rear, 1.f),
                held ? 1.f : entry.launch.scale,
            };
        }
        return count;
    }

    unsigned ActiveCount(unsigned objectId) const
    {
        return std::count_if(entries_.begin(), entries_.end(), [&](const auto& entry) {
            return entry.objectId == objectId && entry.phase != Phase::Free;
        });
    }

private:
    enum class Phase { Free, Held, Flying, Placed, Blast };
    struct Entry {
        Phase phase = Phase::Free;
        unsigned objectId = 0, owner = 0, age = 0;
        uint32_t contactUpdateFlags = 0;
        ShellTether tether{};
        Banana::Launch launch{};
        Banana::Landing landing{};
        BombFuse fuse{};
        ExpandingItemBlast blast{};
        float bombWallResponse = 0.f;
    };
    std::array<Entry, 9> entries_{};
};

}
