#pragma once

#include <cstddef>

namespace PspMenuPreview {
// Menu boot owns the first two 512-stride display surfaces in eDRAM.
struct TrophySurface {
    static constexpr unsigned Width = 352;
    static constexpr unsigned Height = 272;
    static constexpr unsigned Stride = 512;
    static constexpr unsigned TextureHeight = 512;
    static constexpr size_t DisplayBytes = 2 * Stride * Height * 4;
    static constexpr size_t ColorOffset = DisplayBytes;
    static constexpr size_t DepthOffset = ColorOffset + Stride * Height * 4;
    static constexpr size_t End = DepthOffset + Stride * Height * 2;
};
static_assert(TrophySurface::End <= 2 * 1024 * 1024);
static_assert(TrophySurface::ColorOffset % 64 == 0 && TrophySurface::DepthOffset % 64 == 0);
} // namespace PspMenuPreview
