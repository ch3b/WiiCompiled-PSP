#pragma once

#include "menu-vehicle-gu.h"

#include <cstdlib>
#include <memory>

namespace PspMenuPreview {
class VehiclePreview {
public:
    bool Select(unsigned driver, unsigned vehicle);
    void Draw(const GuMatrix& normalToUv) const { DrawVehicleBase(draw_, normalToUv); }
    const VehicleClips& Clips() const { return clips_; }
    const VehicleClips::Clip* WaitClip() const;
    const VehicleAssets::Placement* Placement() const { return hasPlacement_ ? &placement_ : nullptr; }
    unsigned Driver() const { return driver_; }
    unsigned Vehicle() const { return vehicle_; }

private:
    struct Free {
        void operator()(void* data) const { std::free(data); }
    };
    std::unique_ptr<uint8_t, Free> pose_;
    std::unique_ptr<uint16_t, Free> textures_;
    std::unique_ptr<VehicleGuVertex, Free> vertices_;
    VehicleClips clips_;
    VehicleDraw draw_;
    VehicleAssets::Placement placement_{};
    bool hasPlacement_ = false;
    unsigned driver_ = 0xff, vehicle_ = 0xff;
};
} // namespace PspMenuPreview
