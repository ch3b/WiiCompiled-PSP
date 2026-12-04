#pragma once

#include "menu-vehicle-gu.h"

#include <cstdlib>
#include <memory>

namespace PspMenuPreview {
class VehiclePreview {
public:
    bool Select(unsigned driver, unsigned vehicle, bool seated = true);
    bool CacheCard(unsigned slot, const WiiViewMatrix& transform,
                   unsigned captureWidth, unsigned captureHeight, void* menuBuffer) const;
    static const void* CardTexels();
    static constexpr unsigned CardAtlasWidth = 512, CardAtlasHeight = 256, CardWidth = 128, CardHeight = 64;
    static constexpr unsigned CardCount = 12;
    void Draw(const GuMatrix& normalToUv, const VehicleGuTarget& target) const
    {
        DrawVehicle(draw_, normalToUv, target);
    }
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
    std::unique_ptr<uint8_t, Free> textures_;
    std::unique_ptr<VehicleGuVertex, Free> vertices_;
    VehicleClips clips_;
    VehicleDraw draw_;
    VehicleAssets::Placement placement_{};
    bool hasPlacement_ = false;
    unsigned driver_ = 0xff, vehicle_ = 0xff;
};
} // namespace PspMenuPreview
