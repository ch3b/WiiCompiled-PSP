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
    bool DrawPose(std::span<const uint8_t> matrices, unsigned frames, unsigned bones, unsigned frame);
    unsigned Frames(unsigned clip) const { return model_.skin.clips[clip].frames; }
    unsigned Id() const { return id_; }

private:
    struct Free {
        void operator()(void* data) const { std::free(data); }
    };

    std::unique_ptr<uint8_t, Free> mesh_, skin_;
    std::unique_ptr<uint16_t, Free> textureStorage_;
    std::unique_ptr<DriverGuVertex, Free> vertices_;
    std::unique_ptr<std::array<float, 3>, Free> points_;
    DriverBuffers model_;
    DriverGuDraw draw_;
    unsigned id_ = 0xff;
};
} // namespace PspMenuPreview
