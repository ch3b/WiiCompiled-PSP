#include "kart-item-contact.h"

bool CheckNativeKartItemContact(const KartItem::ContactActor& actor, const KartItem::ContactKart& kart,
                                bool boundsOnly, bool (*hull)(Banana::Vector, float))
{
    return KartItem::CheckContact(actor, kart, boundsOnly, hull);
}
