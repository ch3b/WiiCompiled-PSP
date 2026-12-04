#pragma once
#include "menu-vehicle-assets.h"
#include "../menu-trophy/menu-preview-camera.h"

namespace PspMenuPreview {
struct VehicleGuVertex {
    float u, v, nx, ny, nz, x, y, z;
};

struct VehicleDraw {
    struct Part {
        const uint16_t* pixels{};
        unsigned width{}, height{}, format{}, count{}, uWrap{}, vWrap{}, cull{};
        bool normalCoordinates{}, blend{};
    };
    std::array<Part, 32> parts{};
    std::span<VehicleGuVertex> vertices;
    unsigned count{};
};

size_t VehicleVertexCount(const VehicleAssets& asset);
size_t VehicleTextureWords(const VehicleAssets& asset);
bool PrepareVehicleDraw(const VehicleAssets& asset, std::span<uint16_t> textureStorage, VehicleDraw& draw);
void DrawVehicleBase(const VehicleDraw& draw, const GuMatrix& normalToUv);
} // namespace PspMenuPreview
