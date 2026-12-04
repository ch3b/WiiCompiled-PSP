#pragma once

#include "../menu-trophy/trophy-assets.h"

#include <bit>
#include <cmath>

namespace PspMenuPreview {
struct VehicleLayer {
    TrophyBytes sampler, uv;
    unsigned matrixMode{};
    bool trilinear{};
};

struct VehiclePart {
    unsigned vertices{}, triangles{}, layerCount{}, stageCount{}, cull{}, blend{};
    TrophyBytes registers, positions, indices, normals, raster, tev;
    std::array<VehicleLayer, 8> layers;
};

struct VehicleAssets {
    struct Texture {
        unsigned width{}, height{}, alpha{};
        TrophyBytes pixels;
        std::array<TrophyBytes, 7> mipPixels;
        unsigned mipCount{};
    };
    std::array<Texture, 64> textures;
    std::array<VehiclePart, 32> parts;
    struct Placement {
        float seatY{}, seatZ{}, scale{};
    } placement;
    unsigned textureCount{}, partCount{};
    bool hasPlacement{};
    unsigned texturePixelBytes{};

    bool Read(TrophyBytes bytes)
    {
        TrophyReader mesh(bytes);
        const bool hasMips = bytes.size() >= 8 && !std::memcmp(bytes.data(), "WCMKART5", 8);
        const bool hasRaster = hasMips || (bytes.size() >= 8 && !std::memcmp(bytes.data(), "WCMKART4", 8));
        const bool hasMatrixMode = hasRaster ||
                                   (bytes.size() >= 8 && !std::memcmp(bytes.data(), "WCMKART3", 8));
        hasPlacement = hasMatrixMode ||
                       (bytes.size() >= 8 && !std::memcmp(bytes.data(), "WCMKART2", 8));
        if (!mesh.Magic(hasMips ? "WCMKART5" : hasRaster ? "WCMKART4" : hasMatrixMode ? "WCMKART3" :
                        hasPlacement ? "WCMKART2" : "WCMKART1"))
            return false;
        texturePixelBytes = hasMatrixMode ? 4 : 2;
        textureCount = mesh.U16();
        partCount = mesh.U16();
        if (mesh.U32() != 0 || !textureCount || textureCount > textures.size() ||
            !partCount || partCount > parts.size()) return false;
        if (hasPlacement) {
            placement = {std::bit_cast<float>(mesh.U32()), std::bit_cast<float>(mesh.U32()),
                         std::bit_cast<float>(mesh.U32())};
            if (!std::isfinite(placement.seatY) || !std::isfinite(placement.seatZ) ||
                !(placement.scale > 0.0f && placement.scale <= 2.0f))
                return false;
        }
        for (auto& texture : std::span(textures).first(textureCount)) {
            texture.width = mesh.U16();
            texture.height = mesh.U16();
            texture.alpha = mesh.U8();
            const auto padding = mesh.Take(3);
            if (padding.size() != 3 || !texture.width || texture.width > 512 ||
                !texture.height || texture.height > 512 || texture.alpha > 1) return false;
            texture.pixels = mesh.Take(texture.width * texture.height * texturePixelBytes);
            texture.mipCount = hasMips ? padding[0] : 0;
            if (texture.pixels.empty() || texture.mipCount > texture.mipPixels.size()) return false;
            for (unsigned mip = 0; mip < texture.mipCount; ++mip) {
                const unsigned width = std::max(1u, texture.width >> (mip + 1));
                const unsigned height = std::max(1u, texture.height >> (mip + 1));
                texture.mipPixels[mip] = mesh.Take(width * height * texturePixelBytes);
                if (texture.mipPixels[mip].empty()) return false;
            }
        }
        for (auto& part : std::span(parts).first(partCount)) {
            part.vertices = mesh.U16();
            part.triangles = mesh.U16();
            part.layerCount = mesh.U8();
            const unsigned stageField = mesh.U8();
            const bool partHasRaster = hasRaster && (stageField & 0x80);
            part.stageCount = partHasRaster ? stageField & 0x7f : stageField;
            part.cull = mesh.U8();
            part.blend = mesh.U8();
            if (!part.vertices || !part.triangles || part.layerCount > part.layers.size() ||
                !part.stageCount || part.stageCount > 16 || part.cull > 3 || part.blend > 1)
                return false;
            part.registers = mesh.Take(40);
            part.positions = mesh.Take(part.vertices * 12u);
            const unsigned corners = part.triangles * 3u;
            part.indices = mesh.Take(corners * 2u);
            part.normals = mesh.Take(corners * 12u);
            part.raster = partHasRaster ? mesh.Take(corners * 4u) : TrophyBytes{};
            if (partHasRaster && part.raster.empty()) return false;
            TrophyReader indices(part.indices);
            for (unsigned corner = 0; corner < corners; ++corner) {
                if (indices.U16() >= part.vertices) return false;
            }
            if (!indices.Done()) return false;
            for (auto& layer : std::span(part.layers).first(part.layerCount)) {
                layer.sampler = mesh.Take(28);
                if (layer.sampler.empty() || layer.sampler[0] >= textureCount || layer.sampler[1] > 1 ||
                    layer.sampler[2] > 2 || layer.sampler[3] > 2) return false;
                layer.matrixMode = hasMatrixMode ? layer.sampler[7] & (hasMips ? 0x7f : 0xff) : 0;
                layer.trilinear = hasMips && (layer.sampler[7] & 0x80);
                if (layer.trilinear && !textures[layer.sampler[0]].mipCount) return false;
                if (layer.matrixMode > 2) return false;
                layer.uv = layer.sampler[1] == 0 ? mesh.Take(corners * 8u) : TrophyBytes{};
            }
            part.tev = mesh.Take(25 * part.stageCount);
        }
        return mesh.Done();
    }
};

struct VehicleClips {
    struct Clip {
        TrophyBytes name, matrices;
        unsigned frames{}, loop{};
    };
    std::array<Clip, 16> clips;
    unsigned bones{}, count{};

    bool Read(TrophyBytes bytes, unsigned driver)
    {
        TrophyReader reader(bytes);
        if (!reader.Magic("WCMKP001") || reader.U8() != driver) return false;
        bones = reader.U8();
        count = reader.U16();
        if (!bones || !count || count > clips.size()) return false;
        for (auto& clip : std::span(clips).first(count)) {
            clip.name = reader.Take(32);
            clip.frames = reader.U16();
            clip.loop = reader.U8();
            if (reader.U8() != 0 || clip.name.empty() || clip.name[31] != 0 ||
                !clip.frames || clip.frames > 1024 || clip.loop > 1) return false;
            clip.matrices = reader.Take(clip.frames * bones * 48u);
        }
        return reader.Done();
    }
};
} // namespace PspMenuPreview
