#pragma once

#include <array>
#include <cstddef>

namespace PspMenuPreview {
using WiiViewMatrix = std::array<float, 12>;
using PreviewProjection = std::array<float, 16>;

struct alignas(16) GuMatrix {
    std::array<float, 16> columns;
};

constexpr GuMatrix ConvertWiiView(const WiiViewMatrix& view)
{
    return {{view[0], view[4], view[8], 0.0f,
             view[1], view[5], view[9], 0.0f,
             view[2], view[6], view[10], 0.0f,
             view[3], view[7], view[11], 1.0f}};
}

constexpr GuMatrix ConvertWiiProjection(const PreviewProjection& projection)
{
    GuMatrix result{};
    for (std::size_t column = 0; column < 4; ++column) {
        const std::size_t guColumn = column * 4;
        result.columns[guColumn] = projection[column];
        result.columns[guColumn + 1] = projection[column + 4];
        // GX clip depth is [-w, 0]. GE clip depth is [-w, w].
        result.columns[guColumn + 2] = 2.0f * projection[column + 8] + projection[column + 12];
        result.columns[guColumn + 3] = projection[column + 12];
    }
    return result;
}
} // namespace PspMenuPreview
