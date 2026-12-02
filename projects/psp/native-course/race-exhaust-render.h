#pragma once

#include "race-exhaust-sockets.h"

#include <memory>
#include <psptypes.h>

namespace RaceFx {

struct KartExhaustView {
    Kinoko::EGG::Matrix34f pose;
    Kinoko::EGG::Vector3f scale;
    float speed, softSpeedLimit;
    unsigned vehicle, stage;
    int countdown;
    bool accelerateStart, inAction;
};

class RaceExhaust {
public:
    RaceExhaust();
    ~RaceExhaust();
    bool Load();
    void Step(unsigned racer, const KartExhaustView& view);
    unsigned Draw(const ScePspFVector3& right, const ScePspFVector3& up);

private:
    struct Data;
    std::unique_ptr<Data> data_;
};

}
