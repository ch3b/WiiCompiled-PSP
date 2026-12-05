#pragma once

#include "banana-flight.h"
#include "item-fused-math.h"

#include <cstdint>

namespace KartItem {
constexpr uint32_t ContactOwnerProtected = 0x20000;

// PAL CheckItemCollision 80572A88–80572AB0 credits the item owner
// after dispatch, except for explicit suppression and self-contact.
constexpr bool AwardsContactMerit(uint32_t flags, unsigned owner, unsigned target)
{
    return !(flags & 0x8000u) && owner != target;
}

// The local-race removal branch in 807A6D88 latches the removal callback
// once and leaves it for the following Item::Obj update.
constexpr bool ScheduleLocalContactRemoval(uint32_t& flags, uint32_t& updateFlags)
{
    constexpr uint32_t removing = 0xc0;
    constexpr uint32_t removeOnUpdate = 0x80;
    constexpr uint32_t hit = 0x2;
    if (flags & removing) return false;
    flags |= removeOnUpdate;
    updateFlags |= hit;
    return true;
}

// The shared Item::Obj update (8079F808) uses the tick after advancing its age.
constexpr uint32_t UpdateContactOwnerProtection(uint32_t flags, int age)
{
    constexpr uint32_t sevenTickProtection = 0x80000;
    constexpr uint32_t fifteenTickProtection = 0x40000;
    constexpr uint32_t keepFifteenTickProtection = 0x20;
    if (!(flags & ContactOwnerProtected)) return flags;
    if (flags & sevenTickProtection) {
        if (age > 7) flags &= ~ContactOwnerProtected;
    } else if (flags & fifteenTickProtection) {
        if (age > 15 && !(flags & keepFifteenTickProtection)) flags &= ~ContactOwnerProtected;
    } else if (age > 30) {
        flags &= ~ContactOwnerProtected;
    }
    return flags;
}

struct ContactActor {
    Banana::Vector center;
    float radius;
    uint32_t flags;
    uint32_t collisionFlags;
    uint8_t ownerIndex;
    bool hasCollisionObject;
};

struct ContactKart {
    Banana::Vector center;
    float boundingRadius;
    uint8_t racerIndex;
    bool inAction;
};

// Item::Obj::CheckKartCollision (807A14D4) first tests the bounding spheres.
// Only the full check can reach the kart's object hull (8081E25C).
template <typename CheckKartHull>
bool CheckContact(const ContactActor& actor, const ContactKart& kart,
                  bool boundsOnly, CheckKartHull checkKartHull)
{
    constexpr uint32_t tethered = 0x1;
    constexpr uint32_t disableSpheres = 0x4;
    if (!actor.hasCollisionObject || ((actor.flags & tethered) && kart.inAction) ||
        ((actor.flags & ContactOwnerProtected) && actor.ownerIndex == kart.racerIndex) ||
        (actor.collisionFlags & disableSpheres)) {
        return false;
    }

    const float x = actor.center.x - kart.center.x;
    const float y = actor.center.y - kart.center.y;
    const float z = actor.center.z - kart.center.z;
    const float outerRadius = kart.boundingRadius + actor.radius;
    // The source uses a strict squared-distance comparison. If any
    // component already reaches the sum of the radii, the sphere cannot hit.
    if (outerRadius >= 0.f &&
        (x >= outerRadius || x <= -outerRadius || y >= outerRadius || y <= -outerRadius ||
         z >= outerRadius || z <= -outerRadius))
        return false;
    const float distanceSquared = FusedMultiplyAdd(x, x, y * y) + z * z;
    const bool withinBounds = distanceSquared < outerRadius * outerRadius;
    if (boundsOnly || !withinBounds) {
        return withinBounds;
    }

    return distanceSquared < actor.radius * actor.radius || checkKartHull(actor.center, actor.radius);
}
}
