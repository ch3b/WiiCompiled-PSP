#pragma once

#include <psptypes.h>

namespace KartItem {

// Draw state uses PSP world units and the item object's authored basis.
// Object IDs index the item resource set, rather than the roulette icons.
struct Model {
    unsigned objectId;
    ScePspFVector3 position;
    ScePspFVector3 right, up, rear;
    float scale;
    unsigned animationTick = 0;
};

}
