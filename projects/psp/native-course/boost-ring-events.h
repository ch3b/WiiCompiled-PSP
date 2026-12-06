#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace BoostEffects {

struct TextureKey {
    uint8_t first, second;
    uint16_t index;
};

struct ChildStart {
    std::span<const uint8_t, 12> inheritance;
};

class RingEvents {
public:
    bool Bind(std::span<const uint8_t> texture, std::span<const uint8_t> child)
    {
        *this = {};
        // The literal texture keys selected by AnimCurveExecuteTexture
        // (8002D4C0) are 16 bytes. Its texture-name table follows the keys.
        if (texture.size() != 120 || texture[0] != 0xac || texture[1] != 104 ||
            texture[2] != 4 || texture[3] != 1 || texture[4] != 0 ||
            Half(texture, 8) != 6 || Half(texture, 32) != 3 ||
            Half(texture, 84) != 2 ||
            std::memcmp(texture.data() + 96, "\0\x09" "rk_spark", 11) ||
            std::memcmp(texture.data() + 107, "\0\x0a" "rk_ring1_", 12)) return false;
        constexpr std::array frames{0u, 4u, 5u};
        for (unsigned i = 0; i < frames.size(); ++i) {
            const unsigned at = 36 + 16 * i;
            if (Half(texture, at) != frames[i] || texture[at + 2] ||
                Half(texture, at + 14) != unsigned(i != 0))
                return false;
        }
        // The single child command is the age-zero key. Retain the
        // original inheritance fields, as consumed by 8002D730.
        if (child.size() != 88 || child[0] != 0xac || child[2] != 5 ||
            child[3] != 1 || child[4] != 0 || Half(child, 8) != 1 ||
            Half(child, 32) != 1 || Half(child, 36) != 0 ||
            Half(child, 60) != 1 || Half(child, 68) != 16 ||
            std::memcmp(child.data() + 70, "rk_miniTurbo1T0", 16)) return false;
        texture_ = texture;
        child_ = child;
        return true;
    }

    std::optional<TextureKey> Texture(unsigned age) const
    {
        if (texture_.empty()) return {};
        const unsigned key = age < 4 ? 0 : age == 4 ? 1 : 2;
        const unsigned at = 36 + 16 * key;
        return TextureKey{texture_[at + 12], texture_[at + 13], Half(texture_, at + 14)};
    }

    std::optional<ChildStart> Child(unsigned age) const
    {
        if (child_.empty() || age != 0) return {};
        return ChildStart{std::span<const uint8_t, 12>(child_.data() + 48, 12)};
    }

private:
    static uint16_t Half(std::span<const uint8_t> data, unsigned at)
    {
        return uint16_t(unsigned(data[at]) << 8 | data[at + 1]);
    }

    std::span<const uint8_t> texture_, child_;
};

}
