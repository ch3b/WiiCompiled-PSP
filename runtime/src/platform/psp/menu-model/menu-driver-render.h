#pragma once

#include "menu-driver-buffers.h"
#include "../menu-trophy/menu-preview-camera.h"

namespace PspMenuPreview {
struct DriverLightMaps;
struct VehicleGuTarget;
struct DriverGuTexture {
    const void* pixels{};
    unsigned width{}, height{};
};

struct DriverGuVertex {
    float u, v;
    uint32_t rgba;
    float nx, ny, nz, x, y, z;
};

struct DriverGuPoint {
    std::array<float, 3> position;
    DriverNormalMatrix normal;
};

struct DriverGuDraw {
    std::array<DriverGuTexture, 32> textures{};
    std::span<DriverGuVertex> vertices, maskVertices;
    std::span<DriverGuPoint> points;
};
bool PrepareDriverTextures(const DriverBuffers& model, std::span<uint8_t> storage, DriverGuDraw& draw);
bool DrawDriverBase(const DriverBuffers& model, DriverGuDraw& draw, unsigned clip, unsigned frame,
                    const DriverLightMaps* lights = nullptr, const VehicleGuTarget* target = nullptr,
                    const GuMatrix* normalToUv = nullptr);
} // namespace PspMenuPreview
