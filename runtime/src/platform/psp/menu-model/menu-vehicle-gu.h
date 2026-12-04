#pragma once
#include "menu-vehicle-material.h"
#include "menu-preview-target.h"
#include "../menu-trophy/menu-preview-camera.h"

namespace PspMenuPreview {
struct VehicleGuVertex {
    float u, v;
    uint32_t rgba;
    float nx, ny, nz, x, y, z;
};

// A 2x3 affine transform after camera environment projection.
struct VehicleTexTransform {
    float ss{1}, st{}, s{};
    float ts{}, tt{1}, t{};
};

VehicleTexTransform VehicleMayaEnvironmentSrt(float scaleS, float scaleT, float degrees,
                                              float translateS, float translateT);
GuMatrix ComposeVehicleEnvironment(const GuMatrix& normalToUv, const VehicleTexTransform& transform);

struct VehicleDraw {
    struct Part {
        const uint8_t* pixels{};
        unsigned width{}, height{}, format{}, count{}, uWrap{}, vWrap{}, cull{}, mipCount{};
        bool normalCoordinates{}, blend{}, raster{}, constantAlpha{};
        VehicleTexTransform environment;
    };
    struct Reflection {
        const uint8_t* pixels{};
        unsigned width{}, height{}, uWrap{}, vWrap{}, mipCount{};
        VehicleTexTransform environment;
        VehicleReflectionMaterial material;
    };
    std::array<Part, 32> parts{};
    std::array<Reflection, 32> reflections{};
    std::span<VehicleGuVertex> vertices, maskVertices;
    unsigned count{};
};

size_t VehicleVertexCount(const VehicleAssets& asset);
size_t VehicleTextureBytes(const VehicleAssets& asset);
bool PrepareVehicleDraw(const VehicleAssets& asset, std::span<uint8_t> textureStorage, VehicleDraw& draw);
void DrawVehicle(const VehicleDraw& draw, const GuMatrix& normalToUv, const VehicleGuTarget& target);
} // namespace PspMenuPreview
