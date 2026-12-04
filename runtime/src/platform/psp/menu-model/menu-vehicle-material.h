#pragma once

#include "menu-vehicle-assets.h"

namespace PspMenuPreview {
enum class VehicleFinalAlpha { Constant, BaseMask };

struct VehicleReflectionMaterial {
    uint8_t maskScale{};
    uint8_t finalAlpha{};
    VehicleFinalAlpha finalAlphaSource{};
};

// The authored material keeps stage 0 alpha as the mask for additive stage 1.
// Only match the full pair of TEV operations for which this pass is valid.
inline bool DecodeVehicleReflection(const VehiclePart& part, VehicleReflectionMaterial& material)
{
    if (part.layerCount != 2 || part.stageCount != 2 || part.tev.size() != 50 ||
        part.registers.size() != 40 || part.layers[0].sampler.size() != 28 ||
        part.layers[1].sampler.size() != 28 ||
        part.layers[0].sampler[1] != 0 || part.layers[1].sampler[1] != 1)
        return false;
    auto base = part.tev.first(25);
    auto environment = part.tev.last(25);
    auto same = [](TrophyBytes bytes, const auto& fields) {
        return bytes.size() == fields.size() &&
               std::memcmp(bytes.data(), fields.data(), fields.size()) == 0;
    };
    if (base[0] != 0 || base[1] != 0 || environment[0] != 1 || environment[1] != 1 ||
        base[23] != 0 || base[24] != 0 || environment[23] != 0 || environment[24] != 0 ||
        !same(base.subspan(4, 9), std::to_array<uint8_t>({15,8,10,4,0,0,1,0,0})) ||
        !same(base.subspan(14, 9), std::to_array<uint8_t>({7,4,6,7,0,0,1,0,0})))
        return false;
    bool lerpUsesMask = environment[5] == 8 && environment[6] == 1;
    bool lerpUsesTexture = environment[5] == 1 && environment[6] == 8;
    if ((!lerpUsesMask && !lerpUsesTexture) || environment[4] != 15 ||
        !same(environment.subspan(7, 6), std::to_array<uint8_t>({0,0,0,1,0,0})) ||
        !same(environment.subspan(15, 8), std::to_array<uint8_t>({7,7,7,0,0,1,0,0})))
        return false;
    auto constantAlpha = [&](unsigned selector, uint8_t& alpha) {
        if (selector < 28 || selector > 31) return false;
        alpha = part.registers[27 + 4 * (selector - 28)];
        return true;
    };
    if (!constantAlpha(base[13], material.maskScale)) return false;
    switch (environment[14]) {
    case 0:
        material.finalAlphaSource = VehicleFinalAlpha::BaseMask;
        return true;
    case 6:
        material.finalAlphaSource = VehicleFinalAlpha::Constant;
        return constantAlpha(environment[13], material.finalAlpha);
    default:
        return false;
    }
}
} // namespace PspMenuPreview
