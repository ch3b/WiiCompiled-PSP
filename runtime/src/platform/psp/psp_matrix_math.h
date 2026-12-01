#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace PspMatrix {

class ConcatCache {
public:
    struct Entry {
        uint32_t mode = UINT32_MAX;
        std::array<uint8_t, 48> lhs{}, rhs{}, result{};
        std::array<uint8_t, 8> unit{};

        bool Matches(uint32_t currentMode, const uint8_t* a, const uint8_t* b,
                     const uint8_t* constant) const
        {
            return mode == currentMode && std::memcmp(lhs.data(), a, lhs.size()) == 0 &&
                   std::memcmp(rhs.data(), b, rhs.size()) == 0 &&
                   std::memcmp(unit.data(), constant, unit.size()) == 0;
        }

        void RememberInputs(uint32_t currentMode, const uint8_t* a, const uint8_t* b,
                            const uint8_t* constant)
        {
            std::memcpy(lhs.data(), a, lhs.size());
            std::memcpy(rhs.data(), b, rhs.size());
            std::memcpy(unit.data(), constant, unit.size());
            mode = currentMode;
        }
    };

    Entry& Lookup(const uint8_t* a, const uint8_t* b)
    {
        // Use scale and translation as slot hints. The complete byte
        // comparison decides whether a result can be reused.
        uint32_t hash = 0;
        for (unsigned offset : {0u, 12u, 16u, 28u, 32u, 44u}) {
            uint32_t x, y;
            std::memcpy(&x, a + offset, sizeof(x));
            std::memcpy(&y, b + offset, sizeof(y));
            hash = (std::rotl(hash, 7) ^ x) + y;
        }
        return entries_[hash >> 26];
    }

private:
    std::array<Entry, 64> entries_{};
};

inline float AccumulateProduct(float lhs, float rhs, float sum)
{
    // Menu transforms have many zero coefficients. For a finite zero
    // product and normal accumulator, the fused result is exactly the
    // accumulator. Equal-sign zero operands also sum to that same zero
    // in every rounding mode. Preserve the library for mixed zero signs.
    constexpr uint32_t magnitudeMask = 0x7fffffffu;
    constexpr uint32_t infinity = 0x7f800000u;
    constexpr uint32_t minNormal = 0x00800000u;
    const auto lhsBits = std::bit_cast<uint32_t>(lhs);
    const auto rhsBits = std::bit_cast<uint32_t>(rhs);
    const auto sumBits = std::bit_cast<uint32_t>(sum);
    const auto lhsMagnitude = lhsBits & magnitudeMask;
    const auto rhsMagnitude = rhsBits & magnitudeMask;
    const auto sumMagnitude = sumBits & magnitudeMask;
    if ((lhsMagnitude == 0 || rhsMagnitude == 0) &&
        (lhsMagnitude | rhsMagnitude) < infinity) {
        if (sumMagnitude - minNormal < infinity - minNormal) return sum;
        if (sumMagnitude == 0 && ((lhsBits ^ rhsBits ^ sumBits) & ~magnitudeMask) == 0 &&
            ((lhsMagnitude | rhsMagnitude) == 0 || (lhsMagnitude | rhsMagnitude) >= minNormal))
            return sum;
    }
#if defined(MKW_PSP_MATRIX_UNIT_PRODUCT)
    // A normal value times ±1 plus ±0 is the signed product exactly.
    constexpr uint32_t one = 0x3f800000u;
    if (sumMagnitude == 0) {
        if (lhsMagnitude == one && rhsMagnitude - minNormal < infinity - minNormal)
            return std::bit_cast<float>(rhsBits ^ (lhsBits & ~magnitudeMask));
        if (rhsMagnitude == one && lhsMagnitude - minNormal < infinity - minNormal)
            return std::bit_cast<float>(lhsBits ^ (rhsBits & ~magnitudeMask));
    }
#endif
    return std::fmaf(lhs, rhs, sum);
}

}
