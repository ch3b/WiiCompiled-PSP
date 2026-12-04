#pragma once

#include "menu-preview-skin.h"

namespace PspMenuPreview {

inline uint32_t Word(std::span<const uint8_t> data)
{
    return Short(data) | (uint32_t(Short(data.subspan(2))) << 16);
}

inline bool PowerOfTwo(unsigned size)
{
    return size && !(size & (size - 1));
}

inline bool DriverMeshHasRaster(std::span<const uint8_t> bytes)
{
    return bytes.size() >= 12 && !std::memcmp(bytes.data(), "WCMMESH3", 8);
}

inline unsigned DriverMeshPixelBytes(std::span<const uint8_t> bytes)
{
    if (bytes.size() < 12) return 0;
    if (DriverMeshHasRaster(bytes) || !std::memcmp(bytes.data(), "WCMMESH2", 8)) return 4;
    return !std::memcmp(bytes.data(), "WCMMESH1", 8) ? 2 : 0;
}

inline constexpr unsigned DriverRasterBytes = 60;
inline constexpr unsigned DriverTevStageBytes = 25;

inline bool ReadMesh(std::span<const uint8_t> bytes, unsigned driver, const Skin& skin)
{
    const bool hasRaster = DriverMeshHasRaster(bytes);
    const unsigned pixelBytes = DriverMeshPixelBytes(bytes);
    if (!pixelBytes ||
        bytes[8] != driver || bytes[10] != skin.meshes || bytes[11] != skin.bones) return false;
    const unsigned textures = bytes[9];
    bytes = bytes.subspan(12);
    for (unsigned texture = 0; texture < textures; ++texture) {
        if (bytes.size() < 8) return false;
        const unsigned width = Short(bytes), height = Short(bytes.subspan(2));
        if (!PowerOfTwo(width) || !PowerOfTwo(height) || width > 512 || height > 512 ||
            bytes[4] > 1) return false;
        bytes = bytes.subspan(8);
        const unsigned size = width * height * pixelBytes;
        if (size > bytes.size()) return false;
        bytes = bytes.subspan(size);
    }
    auto weights = skin.weights;
    for (unsigned part = 0; part < skin.meshes; ++part) {
        if (bytes.size() < 8 || weights.size() < 4) return false;
        const unsigned vertices = Short(bytes), triangles = Word(bytes.subspan(2));
        const unsigned layers = bytes[6];
        if (!vertices || vertices != Short(weights) || !triangles || triangles > 10000) return false;
        bytes = bytes.subspan(8);
        const size_t positionBytes = size_t(vertices) * 3 * sizeof(float);
        const size_t corners = 3 * size_t(triangles);
        const size_t geometryBytes = positionBytes + corners * (sizeof(uint16_t) + 3 * sizeof(float));
        if (geometryBytes > bytes.size()) return false;
        auto indices = bytes.subspan(positionBytes, corners * sizeof(uint16_t));
        while (!indices.empty()) {
            if (Short(indices) >= vertices) return false;
            indices = indices.subspan(2);
        }
        bytes = bytes.subspan(geometryBytes);
        if (hasRaster) {
            if (bytes.size() < DriverRasterBytes || !bytes[0] || bytes[0] > 16 ||
                bytes[1] > 2 || bytes[2] || bytes[3]) return false;
            const size_t size = DriverRasterBytes + corners * 4 + bytes[0] * DriverTevStageBytes;
            if (size > bytes.size()) return false;
            bytes = bytes.subspan(size);
        }
        for (unsigned layer = 0; layer < layers; ++layer) {
            if (bytes.size() < 28 || bytes[0] >= textures || bytes[1] > 1 ||
                bytes[2] > 2 || bytes[3] > 2) return false;
            const unsigned mode = bytes[1];
            bytes = bytes.subspan(28);
            const size_t uvBytes = mode == 0 ? corners * 2 * sizeof(float) : 0;
            if (uvBytes > bytes.size()) return false;
            bytes = bytes.subspan(uvBytes);
        }
        weights = weights.subspan(4);
        for (unsigned vertex = 0; vertex < vertices; ++vertex) {
            if (weights.empty()) return false;
            const unsigned length = 1 + 5 * weights[0];
            if (length > weights.size()) return false;
            weights = weights.subspan(length);
        }
    }
    return bytes.empty() && weights.empty();
}

} // namespace PspMenuPreview
