#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace PspMenuPreview {
struct DriverLightMaps {
    static constexpr unsigned Side = 32;
    using Image = std::array<uint8_t, Side * Side * 4>;
    alignas(64) Image diffuse;
    alignas(64) Image highlight;

    bool Read(std::span<const uint8_t> bytes);
    static const DriverLightMaps* PreRace();
};
} // namespace PspMenuPreview
