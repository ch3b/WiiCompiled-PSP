#pragma once

#include "menu-vehicle-assets.h"

namespace PspMenuPreview {
enum class VehicleFinalAlpha { Constant, BaseMask };
enum class VehicleReflectionStrength : uint8_t { BaseAlpha, Constant, Raster, RasterDouble };

struct VehicleReflectionMaterial {
    uint8_t maskScale{};
    uint8_t finalAlpha{};
    VehicleFinalAlpha finalAlphaSource{};
    VehicleReflectionStrength strength{};
};

// The projected translucent recipe selects Konst alpha in its sole stage.
// The B input is unused because the interpolation factor is GX_CA_ZERO.
inline int ProjectedVehicleAlpha(const VehiclePart& part)
{
    constexpr auto color = std::to_array<uint8_t>({10,8,2,4,2,0,1,1,0});
    constexpr auto alpha = std::to_array<uint8_t>({7,7,0,0,1,0,0});
    if (!part.blend || part.layerCount != 1 || part.stageCount != 1 || part.tev.size() != 25 ||
        part.layers[0].sampler.size() != 28 || part.layers[0].sampler[1] != 1 ||
        part.registers.size() != 40 || part.tev[0] != 0 || part.tev[1] != 0 ||
        std::memcmp(part.tev.data() + 4, color.data(), color.size()) != 0 ||
        part.tev[14] != 6 || (part.tev[15] != 1 && part.tev[15] != 7) ||
        std::memcmp(part.tev.data() + 16, alpha.data(), alpha.size()) != 0 ||
        part.tev[23] != 0 || part.tev[24] != 0)
        return -1;
    const unsigned selector = part.tev[13];
    return selector >= 28 && selector <= 31 ? part.registers[27 + 4 * (selector - 28)] : -1;
}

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
    auto constantAlpha = [&](unsigned selector, uint8_t& alpha) {
        if (selector < 28 || selector > 31) return false;
        alpha = part.registers[27 + 4 * (selector - 28)];
        return true;
    };

    // Opaque GX materials that add TEXC × replicated Konst alpha to CPREV.
    // The authored vertex/constant base color is already in the raster stream.
    if (!part.blend && !part.raster.empty() &&
        same(environment.subspan(4, 9), std::to_array<uint8_t>({15,8,14,0,0,0,1,0,0}))) {
        material.strength = VehicleReflectionStrength::Constant;
        return constantAlpha(environment[3], material.maskScale);
    }

    if (!part.blend && !part.raster.empty()) {
        const auto rgb = environment.subspan(4, 9);
        // GX_COLOR_NULL (BP channel 7) makes the base raster term zero.
        // The cooker already checked that the base color register is zero.
        if (base[2] == 7 && environment[2] == 0 &&
            same(rgb, std::to_array<uint8_t>({15,8,10,0,0,0,1,1,0}))) {
            material.strength = VehicleReflectionStrength::RasterDouble;
            material.maskScale = 255;
            return true;
        }
        // Shared raster channel. The texture and raster factors can commute.
        if (base[2] == environment[2] &&
            (same(rgb, std::to_array<uint8_t>({15,8,10,0,0,0,1,0,0})) ||
             same(rgb, std::to_array<uint8_t>({15,10,8,0,0,0,1,0,0})))) {
            material.strength = VehicleReflectionStrength::Raster;
            material.maskScale = 255;
            return true;
        }
    }

    const bool lerpUsesMask = environment[5] == 8 && environment[6] == 1;
    const bool lerpUsesTexture = environment[5] == 1 && environment[6] == 8;
    if ((!lerpUsesMask && !lerpUsesTexture) || environment[4] != 15 ||
        !same(environment.subspan(7, 6), std::to_array<uint8_t>({0,0,0,1,0,0})) ||
        !same(environment.subspan(15, 8), std::to_array<uint8_t>({7,7,0,0,1,0,0})) ||
        !constantAlpha(base[13], material.maskScale))
        return false;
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
