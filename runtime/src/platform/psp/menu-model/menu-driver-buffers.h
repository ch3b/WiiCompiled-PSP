#pragma once

#include "menu-preview-mesh.h"

namespace PspMenuPreview {
enum DriverTextureFormat : unsigned { DriverRgb565, DriverRgba4444, DriverRgba8888 };

struct DriverTexture {
    std::span<const uint8_t> pixels;
    unsigned width{}, height{};
    DriverTextureFormat format{};
    unsigned PixelBytes() const { return format == DriverRgba8888 ? 4 : 2; }
};

struct DriverPart {
    std::span<const uint8_t> positions, indices, normals, weights, uv;
    std::span<const uint8_t> material, rasterColors, tev, layers;
    unsigned vertices{}, corners{}, texture{}, wrapU{}, wrapV{};
    bool blend = false;
};

struct DriverBuffers {
    std::array<DriverTexture, 64> textures{};
    std::array<DriverPart, 32> parts{};
    Skin skin{};
    unsigned textureCount{}, partCount{};
    size_t corners{}, maxVertices{};

    bool Prepare(std::span<const uint8_t> mesh, std::span<const uint8_t> skinData, unsigned driver)
    {
        if (!ReadSkin(skinData, driver, skin) || !ReadMesh(mesh, driver, skin)) return false;
        textureCount = mesh[9];
        partCount = skin.meshes;
        if (textureCount > textures.size() || partCount > parts.size()) return false;
        corners = maxVertices = 0;
        const bool hasRaster = DriverMeshHasRaster(mesh);
        const unsigned pixelBytes = DriverMeshPixelBytes(mesh);
        mesh = mesh.subspan(12);
        for (auto& texture : std::span(textures).first(textureCount)) {
            texture.width = Short(mesh);
            texture.height = Short(mesh.subspan(2));
            texture.format = pixelBytes == 4 ? DriverRgba8888 :
                             mesh[4] ? DriverRgba4444 : DriverRgb565;
            const size_t bytes = texture.width * texture.height * pixelBytes;
            texture.pixels = mesh.subspan(8, bytes);
            mesh = mesh.subspan(8 + bytes);
        }

        auto weights = skin.weights;
        for (auto& part : std::span(parts).first(partCount)) {
            part = {};
            part.vertices = Short(mesh);
            part.corners = 3 * Word(mesh.subspan(2));
            part.blend = mesh[7];
            const unsigned layers = mesh[6];
            mesh = mesh.subspan(8);
            part.positions = mesh.first(part.vertices * 12u);
            part.indices = mesh.subspan(part.positions.size(), part.corners * 2u);
            part.normals = mesh.subspan(part.positions.size() + part.indices.size(), part.corners * 12u);
            mesh = mesh.subspan(part.positions.size() + part.corners * 14u);
            if (hasRaster) {
                const size_t stageBytes = mesh[0] * DriverTevStageBytes;
                part.material = mesh.first(DriverRasterBytes);
                part.rasterColors = mesh.subspan(DriverRasterBytes, part.corners * 4u);
                part.tev = mesh.subspan(DriverRasterBytes + part.rasterColors.size(), stageBytes);
                mesh = mesh.subspan(DriverRasterBytes + part.rasterColors.size() + stageBytes);
            }
            weights = weights.subspan(4);
            const auto* begin = weights.data();
            for (unsigned vertex = 0; vertex < part.vertices; ++vertex)
                weights = weights.subspan(1 + 5 * weights[0]);
            part.weights = {begin, weights.data()};

            const auto* layerStart = mesh.data();
            for (unsigned layer = 0; layer < layers; ++layer) {
                const bool base = mesh[1] == 0;
                const size_t uvBytes = base ? part.corners * 8u : 0;
                if (base && part.uv.empty()) {
                    part.texture = mesh[0];
                    part.wrapU = mesh[2];
                    part.wrapV = mesh[3];
                    part.uv = mesh.subspan(28, uvBytes);
                }
                mesh = mesh.subspan(28 + uvBytes);
            }
            part.layers = {layerStart, mesh.data()};
            if (part.uv.empty()) return false;
            corners += part.corners;
            if (part.vertices > maxVertices) maxVertices = part.vertices;
        }
        return true;
    }
};
} // namespace PspMenuPreview
