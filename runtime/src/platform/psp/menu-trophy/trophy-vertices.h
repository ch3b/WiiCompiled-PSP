#pragma once

#include "trophy-assets.h"

#include <bit>

namespace PspMenuPreview {
struct TrophyVertex {
    float u, v;
    uint32_t rgba;
    float x, y, z;
};

struct TrophyNormalVertex {
    float nx, ny, nz;
    float x, y, z;
};

inline size_t TrophyVertexCount(const TrophyAssets& assets)
{
    size_t count = 0;
    for (const auto& part : std::span(assets.parts).first(assets.partCount))
        count += part.triangles * 3u;
    return count;
}

inline bool BuildTrophyBase(const TrophyAssets& assets, std::span<TrophyVertex> output)
{
    if (output.size() != TrophyVertexCount(assets)) return false;

    for (const auto& part : std::span(assets.parts).first(assets.partCount)) {
        if (part.layer[0].mapMode != 0 || part.tev[0] != 0 || part.tev[1] != 0)
            return false;
        uint32_t rgba = 0xffffffffu;
        if (part.stages > 1) {
            TrophyReader registers(part.registers);
            rgba = 0xff000000u;
            for (unsigned shift = 0; shift < 24; shift += 8) {
                const unsigned channel = registers.U16();
                if (channel > 255) return false;
                rgba |= uint32_t(channel) << shift;
            }
        }
        const unsigned corners = 3 * part.triangles;
        TrophyReader indices(part.indices), uv(part.layer[0].uv);
        for (auto& vertex : output.first(corners)) {
            const unsigned position = 12 * indices.U16();
            TrophyReader xyz(part.positions.subspan(position, 12));
            vertex = {std::bit_cast<float>(uv.U32()), std::bit_cast<float>(uv.U32()), rgba,
                      std::bit_cast<float>(xyz.U32()), std::bit_cast<float>(xyz.U32()),
                      std::bit_cast<float>(xyz.U32())};
        }
        output = output.subspan(corners);
    }
    return true;
}
inline bool BuildTrophyNormals(const TrophyAssets& assets, std::span<const TrophyVertex> base,
                               std::span<TrophyNormalVertex> output)
{
    if (base.size() != output.size() || output.size() != TrophyVertexCount(assets)) return false;
    for (const auto& part : std::span(assets.parts).first(assets.partCount)) {
        const size_t corners = part.triangles * 3u;
        TrophyReader normals(part.normals);
        for (size_t i = 0; i < corners; ++i) {
            const auto& source = base[i];
            output[i] = {std::bit_cast<float>(normals.U32()), std::bit_cast<float>(normals.U32()),
                         std::bit_cast<float>(normals.U32()), source.x, source.y, source.z};
        }
        if (!normals.Done()) return false;
        base = base.subspan(corners);
        output = output.subspan(corners);
    }
    return true;
}
} // namespace PspMenuPreview
