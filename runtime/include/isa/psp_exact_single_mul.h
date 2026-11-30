#pragma once

#include <bit>
#include <cstdint>

// Allegrex executes float multiplication in hardware but uses software for
// double arithmetic. A product of two exact binary32 inputs fits in binary64
// without rounding. For normal binary32 outputs, one hardware rounding gives
// the same result as the double multiply followed by the reference narrowing.
inline bool PspTryMultiplyExactSingles(double a, double c, double& result)
{
    const uint64_t aBits = std::bit_cast<uint64_t>(a);
    const uint64_t cBits = std::bit_cast<uint64_t>(c);
    const uint32_t aExp = (aBits >> 52) & 0x7ff;
    const uint32_t cExp = (cBits >> 52) & 0x7ff;
    constexpr uint32_t minDoubleExponent = 1023 - 126;
    constexpr uint32_t maxDoubleExponent = 1023 + 127;
    constexpr uint64_t belowFloatLsb = (uint64_t{1} << 29) - 1;
    if (((aBits | cBits) & belowFloatLsb) ||
        aExp - minDoubleExponent > maxDoubleExponent - minDoubleExponent ||
        cExp - minDoubleExponent > maxDoubleExponent - minDoubleExponent)
        return false;

    const uint32_t exponentSum = aExp + cExp;
    if (exponentSum - (2 * 1023 - 126) > 126 + 125)
        return false;
    const auto narrow = [](uint64_t bits, uint32_t exponent) {
        const uint32_t sign = static_cast<uint32_t>(bits >> 32) & 0x80000000u;
        const uint32_t fraction = static_cast<uint32_t>(bits >> 29) & 0x007fffffu;
        return std::bit_cast<float>(sign | ((exponent - 896u) << 23) | fraction);
    };
    const uint32_t product = std::bit_cast<uint32_t>(narrow(aBits, aExp) * narrow(cBits, cExp));
    const uint64_t sign = uint64_t(product & 0x80000000u) << 32;
    const uint64_t magnitude = uint64_t(product & 0x7fffffffu) << 29;
    result = std::bit_cast<double>(sign | (magnitude + (uint64_t{896} << 52)));
    return true;
}

// Use this when the caller already has the guest lfs input bits. Keep the
// arithmetic in binary32 and materialize binary64 only for the guest ABI.
// Exclude underflow, overflow, non-finite values and subnormal operands.
inline bool PspTryMultiplyLoadedSingles(uint32_t a, uint32_t c, double& result)
{
    const uint32_t aExp = (a >> 23) & 0xffu;
    const uint32_t cExp = (c >> 23) & 0xffu;
    uint32_t product;
    if (((a | c) & 0x7fffffffu) == 0 ||
        (aExp - 1u < 254u && (c & 0x7fffffffu) == 0) ||
        (cExp - 1u < 254u && (a & 0x7fffffffu) == 0)) {
        product = (a ^ c) & 0x80000000u;
        result = std::bit_cast<double>(uint64_t{product} << 32);
        return true;
    }

    if (aExp - 1u >= 254u || cExp - 1u >= 254u || aExp + cExp - 128u > 251u)
        return false;

    product = std::bit_cast<uint32_t>(std::bit_cast<float>(a) * std::bit_cast<float>(c));
    const uint64_t sign = uint64_t{product & 0x80000000u} << 32;
    const uint64_t magnitude = uint64_t{product & 0x7fffffffu} << 29;
    result = std::bit_cast<double>(sign | (magnitude + (uint64_t{896} << 52)));
    return true;
}
