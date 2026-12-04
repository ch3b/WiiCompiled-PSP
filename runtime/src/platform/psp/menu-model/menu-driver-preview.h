#pragma once

#include "menu-driver-render.h"

#include <cstdlib>
#include <memory>

namespace PspMenuPreview {
class VehiclePreview;
class DriverPreview {
public:
    bool Select(unsigned id);
    bool Draw(unsigned clip, unsigned frame);
    bool DrawCharacter(unsigned ticks, bool confirmed, void* menuBuffer);
    bool DrawSeated(VehiclePreview& vehicle, unsigned ticks, bool left, void* menuBuffer);

    unsigned Frames(unsigned clip) const { return model_.skin.clips[clip].frames; }
    unsigned Id() const { return id_; }

private:
    bool DrawPose(std::span<const uint8_t> matrices, unsigned frames, unsigned bones, unsigned frame,
                  const DriverLightMaps* lights, const VehicleGuTarget& target, const GuMatrix& normalToUv);
    struct Free {
        void operator()(void* data) const { std::free(data); }
    };

    std::unique_ptr<uint8_t, Free> mesh_, skin_;
    std::unique_ptr<uint8_t, Free> textureStorage_;
    std::unique_ptr<DriverGuVertex, Free> vertices_;
    std::unique_ptr<DriverGuPoint, Free> points_;
    DriverBuffers model_;
    DriverGuDraw draw_;
    unsigned id_ = 0xff;
};
} // namespace PspMenuPreview
