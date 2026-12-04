#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace PspMenuPreview {
using TrophyBytes = std::span<const uint8_t>;

class TrophyReader {
public:
    explicit TrophyReader(TrophyBytes bytes) : remaining(bytes) {}

    TrophyBytes Take(size_t count)
    {
        if (!valid || count > remaining.size()) {
            valid = false;
            return {};
        }
        auto bytes = remaining.first(count);
        remaining = remaining.subspan(count);
        return bytes;
    }

    unsigned U8() { const auto b = Take(1); return b.empty() ? 0 : b[0]; }
    unsigned U16() { const unsigned lo = U8(); return lo | (U8() << 8); }
    uint32_t U32() { const uint32_t lo = U16(); return lo | (uint32_t(U16()) << 16); }
    bool Magic(const char* signature)
    {
        const auto bytes = Take(8);
        return valid && std::memcmp(bytes.data(), signature, 8) == 0;
    }
    bool Done() const { return valid && remaining.empty(); }

private:
    TrophyBytes remaining;
    bool valid = true;
};

struct TrophyLayer {
    unsigned texture{}, mapMode{};
    TrophyBytes sampler, uv;
};

struct TrophyPart {
    unsigned triangles{}, layers{}, stages{}, blend{}, alphaReference{};
    TrophyBytes registers, positions, indices, normals, tev;
    std::array<TrophyLayer, 8> layer;
};

struct TrophyTexture {
    unsigned width{}, height{};
    TrophyBytes pixels;
};

struct TrophyAssets {
    std::array<TrophyTexture, 16> textures;
    std::array<TrophyPart, 16> parts;
    unsigned textureCount{}, partCount{}, frameCount{};
    TrophyBytes poses;

    bool Read(TrophyBytes geometry, TrophyBytes animation)
    {
        TrophyReader pose(animation);
        if (!pose.Magic("WCTRP001")) return false;
        frameCount = pose.U32();
        if (!frameCount || frameCount > 4096 || pose.U32() != 1) return false;
        poses = pose.Take(frameCount * 48u);
        if (!pose.Done()) return false;

        TrophyReader mesh(geometry);
        if (!mesh.Magic("WCTRG003")) return false;
        textureCount = mesh.U32();
        partCount = mesh.U32();
        const unsigned expectedTriangles = mesh.U32();
        const unsigned expectedReflective = mesh.U32();
        if (!textureCount || textureCount > textures.size() || !partCount || partCount > parts.size())
            return false;

        for (auto& texture : std::span(textures).first(textureCount)) {
            texture.width = mesh.U16();
            texture.height = mesh.U16();
            const auto size = mesh.U32();
            if (!texture.width || texture.width > 512 || !texture.height || texture.height > 512 ||
                size != 2 * texture.width * texture.height)
                return false;
            texture.pixels = mesh.Take(size);
        }

        unsigned triangles = 0, reflective = 0;
        for (auto& part : std::span(parts).first(partCount)) {
            const unsigned vertices = mesh.U32();
            part.triangles = mesh.U32();
            part.layers = mesh.U8();
            part.stages = mesh.U8();
            part.blend = mesh.U8();
            part.alphaReference = mesh.U8();
            if (!vertices || vertices > 65535 || !part.triangles || part.triangles > 65535 ||
                !part.layers || part.layers > part.layer.size() || !part.stages || part.stages > 16)
                return false;

            const unsigned corners = part.triangles * 3;
            part.registers = mesh.Take(41);
            part.positions = mesh.Take(vertices * 12u);
            part.indices = mesh.Take(corners * 2u);
            part.normals = mesh.Take(corners * 12u);
            TrophyReader index(part.indices);
            for (unsigned corner = 0; corner < corners; ++corner)
                if (index.U16() >= vertices) return false;
            if (!index.Done()) return false;

            for (auto& layer : std::span(part.layer).first(part.layers)) {
                layer.sampler = mesh.Take(28);
                if (layer.sampler.empty()) return false;
                layer.texture = layer.sampler[0];
                layer.mapMode = layer.sampler[1];
                if (layer.texture >= textureCount || layer.mapMode > 1) return false;
                layer.uv = layer.mapMode == 0 ? mesh.Take(corners * 8u) : TrophyBytes{};
            }
            part.tev = mesh.Take(part.stages * 25u);
            triangles += part.triangles;
            reflective += part.stages > 1;
        }
        return mesh.Done() && triangles == expectedTriangles && reflective == expectedReflective;
    }
};
} // namespace PspMenuPreview
