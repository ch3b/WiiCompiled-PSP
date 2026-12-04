#pragma once

#include "menu-driver-buffers.h"

namespace PspMenuPreview {
struct DriverGuTexture {
    const void* pixels{};
    unsigned width{}, height{};
};

struct DriverGuVertex {
    float u, v, x, y, z;
};

struct DriverGuDraw {
    std::array<DriverGuTexture, 32> textures{};
    std::span<DriverGuVertex> vertices;
    std::span<std::array<float, 3>> points;
};
bool PrepareDriverTextures(const DriverBuffers& model, std::span<uint16_t> storage, DriverGuDraw& draw);
bool DrawDriverBase(const DriverBuffers& model, DriverGuDraw& draw, unsigned clip, unsigned frame);
} // namespace PspMenuPreview
