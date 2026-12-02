#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace PspNativeMenu {

enum class CupImage : uint8_t {
    Mushroom, Flower, Star, Special, Shell, Banana, Leaf, Lightning, Locked, Checker, Count,
};

inline constexpr unsigned kAtlasWidth = 512;
inline constexpr unsigned kAtlasHeight = 128;
inline constexpr unsigned kCellSize = 64;
inline constexpr std::array<uint8_t, 16> kAtlasHeader{
    'W', 'C', 'C', 'A', 1, 0, 16, 0, 0, 2, 128, 0, 0, 0, 0, 0,
};
inline constexpr size_t kAtlasBytes = kAtlasWidth * kAtlasHeight * 4;

// The packed image uses the GE's 16-byte by 8-row swizzle order.
constexpr size_t SwizzledOffset(unsigned x, unsigned y)
{
    constexpr unsigned pitch = kAtlasWidth * 4;
    const unsigned byteX = x * 4;
    return (y / 8) * pitch * 8 + (byteX / 16) * 128 + (y % 8) * 16 + byteX % 16;
}

struct AtlasRect { unsigned x, y, width, height; };

constexpr AtlasRect CupImageRect(CupImage image)
{
    const auto index = static_cast<unsigned>(image);
    if (index >= static_cast<unsigned>(CupImage::Count)) return {};
    const unsigned edge = image == CupImage::Checker ? 32 : kCellSize;
    return {(index % 8) * kCellSize, (index / 8) * kCellSize, edge, edge};
}

inline const uint8_t* CupAtlasTexels(std::span<const uint8_t> pack)
{
    if (pack.size() != kAtlasHeader.size() + kAtlasBytes ||
        (reinterpret_cast<uintptr_t>(pack.data()) & 15))
        return nullptr;
    for (size_t i = 0; i < kAtlasHeader.size(); ++i)
        if (pack[i] != kAtlasHeader[i]) return nullptr;
    return pack.data() + kAtlasHeader.size();
}

struct CupSprite {
    CupImage image;
    float x, y, width, height;
};

// Call inside an open GE list with the desired blend and scissor state.
// Keep packed storage alive until the submitted list finishes.
bool DrawCupSprites(std::span<const uint8_t> pack, std::span<const CupSprite> sprites);

} // namespace PspNativeMenu
