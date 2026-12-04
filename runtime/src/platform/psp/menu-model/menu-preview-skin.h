#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace PspMenuPreview {

struct Skin {
    struct Clip {
        std::span<const uint8_t> matrices{};
        unsigned frames = 0;
    };
    std::array<Clip, 2> clips{};
    std::span<const uint8_t> weights{};
    unsigned bones = 0;
    unsigned meshes = 0;
};

inline unsigned Short(std::span<const uint8_t> data)
{
    return unsigned(data[0]) | (unsigned(data[1]) << 8);
}

inline bool ReadSkin(std::span<const uint8_t> bytes, unsigned driver, Skin& skin)
{
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "WCMSKIN1", 8) ||
        bytes[8] != driver || !bytes[9] || !bytes[10] || bytes[11] != 2) return false;
    Skin parsed;
    parsed.bones = bytes[9];
    parsed.meshes = bytes[10];
    bytes = bytes.subspan(12);
    for (unsigned i = 0; i < 2; ++i) {
        if (bytes.size() < 12) return false;
        const std::string_view name(reinterpret_cast<const char*>(bytes.data()), 8);
        const unsigned index = name == "sel_wait" ? 0 : name == std::string_view("sel_gut", 8) ? 1 : 2;
        if (index >= 2 || parsed.clips[index].frames) return false;
        const unsigned frames = Short(bytes.subspan(8));
        const size_t matrixBytes = size_t(frames) * parsed.bones * 12 * sizeof(float);
        bytes = bytes.subspan(12);
        if (!frames || matrixBytes > bytes.size()) return false;
        parsed.clips[index] = {bytes.first(matrixBytes), frames};
        bytes = bytes.subspan(matrixBytes);
    }
    parsed.weights = bytes;
    for (unsigned mesh = 0; mesh < parsed.meshes; ++mesh) {
        if (bytes.size() < 4) return false;
        const unsigned vertices = Short(bytes);
        bytes = bytes.subspan(4);
        if (!vertices) return false;
        for (unsigned vertex = 0; vertex < vertices; ++vertex) {
            if (bytes.empty()) return false;
            const unsigned influences = bytes[0];
            bytes = bytes.subspan(1);
            if (influences > 3 || 5 * influences > bytes.size()) return false;
            for (unsigned influence = 0; influence < influences; ++influence) {
                float weight;
                std::memcpy(&weight, bytes.data() + 1, sizeof(weight));
                if (bytes[0] >= parsed.bones || !std::isfinite(weight) || weight < 0) return false;
                bytes = bytes.subspan(5);
            }
        }
    }
    if (!bytes.empty()) return false;
    skin = parsed;
    return true;
}

using DriverNormalMatrix = std::array<float, 9>;

inline DriverNormalMatrix DriverInverseTranspose(DriverNormalMatrix m)
{
    // Hidden joints can have an authored uniform scale near 1e-15. Bring
    // these matrices into range before forming the cubic determinant.
    float magnitude = 0;
    for (auto element : m) magnitude = std::max(magnitude, std::fabs(element));
    float scale = 1.0f;
    if (magnitude > 0 && (magnitude < 1.0e-6f || magnitude > 1.0e6f)) {
        scale = magnitude;
        for (auto& element : m) element /= scale;
    }
    DriverNormalMatrix cofactors{
        m[4] * m[8] - m[5] * m[7], m[5] * m[6] - m[3] * m[8], m[3] * m[7] - m[4] * m[6],
        m[2] * m[7] - m[1] * m[8], m[0] * m[8] - m[2] * m[6], m[1] * m[6] - m[0] * m[7],
        m[1] * m[5] - m[2] * m[4], m[2] * m[3] - m[0] * m[5], m[0] * m[4] - m[1] * m[3],
    };
    const float determinant = m[0] * cofactors[0] + m[1] * cofactors[1] + m[2] * cofactors[2];
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float inverse = (1.0f / determinant) / scale;
    if (!std::isfinite(inverse))
        return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (auto& element : cofactors) element *= inverse;
    return cofactors;
}

inline std::array<float, 3> SkinPoint(const Skin& skin, unsigned clip, unsigned frame,
                                      std::array<float, 3> point, std::span<const uint8_t> influences,
                                      DriverNormalMatrix* normal = nullptr)
{
    const auto& selected = skin.clips[clip];
    if (influences.empty()) {
        if (normal) *normal = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        return point;
    }
    std::array<float, 3> result{};
    DriverNormalMatrix blended{};
    while (!influences.empty()) {
        float weight;
        std::memcpy(&weight, influences.data() + 1, sizeof(weight));
        const auto offset = (size_t(frame) * skin.bones + influences[0]) * 12 * sizeof(float);
        std::array<float, 12> matrix;
        std::memcpy(matrix.data(), selected.matrices.data() + offset, sizeof(matrix));
        for (unsigned row = 0; row < 3; ++row) {
            result[row] += weight * (matrix[4 * row] * point[0] + matrix[4 * row + 1] * point[1] +
                                     matrix[4 * row + 2] * point[2] + matrix[4 * row + 3]);
            if (normal)
                for (unsigned column = 0; column < 3; ++column)
                    blended[3 * row + column] += weight * matrix[4 * row + column];
        }
        influences = influences.subspan(5);
    }
    // NW4R constructs the normal matrix from the final view-position transform.
    // The menu view is rigid, so its rotation can be applied during projection.
    if (normal) *normal = DriverInverseTranspose(blended);
    return result;
}

}  // namespace PspMenuPreview
