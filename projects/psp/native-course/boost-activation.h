#pragma once

namespace BoostEffects {

struct Activation {
    unsigned serial = 0;
    unsigned tick = 0;

    void Start(unsigned itemTick, bool beforeItemStep)
    {
        if (!++serial) ++serial;
        tick = itemTick + unsigned(beforeItemStep);
    }

    unsigned Age(unsigned itemTick) const { return itemTick - tick; }
};

}
