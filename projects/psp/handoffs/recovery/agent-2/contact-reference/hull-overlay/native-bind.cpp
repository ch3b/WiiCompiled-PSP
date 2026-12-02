#include "kart-item-contact.h"

#include "game/field/ObjectCollisionKart.hh"
#include "game/kart/KartCollide.hh"
#include "game/kart/KartObject.hh"

namespace KartItem {
bool CheckNativeContact(const ContactActor& actor, Kinoko::Kart::KartObject& kart, uint8_t racerIndex)
{
    using Kinoko::Kart::eStatus;
    const auto& point = kart.pos();
    const ContactKart target{{point.x, point.y, point.z}, kart.collide()->boundingRadius(), racerIndex,
                             kart.status().onBit(eStatus::InAction)};
    return CheckContact(actor, target, false, [&kart](Banana::Vector center, float radius) {
        return kart.objectCollisionKart()->checkItemSphere(kart.pose(), kart.velocity(),
                                                          {center.x, center.y, center.z}, radius);
    });
}
}
