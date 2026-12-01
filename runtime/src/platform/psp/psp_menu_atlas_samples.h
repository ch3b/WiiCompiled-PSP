#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace PspGx {
// IA4 uses 8x4 texel tiles with one byte per texel. At step four only
// the first and fifth bytes of each complete tile affect the decode.
inline std::size_t Ia4SampleSnapshotSize(unsigned width, unsigned height, unsigned step)
{
    return step == 4 && width % 8 == 0 && height % 4 == 0
        ? std::size_t{width} * height / 16 : 0;
}

inline void CaptureIa4Samples(const uint8_t* source, std::span<uint8_t> snapshot)
{
    for (std::size_t i = 0; i < snapshot.size(); i += 2, source += 32) {
        snapshot[i] = source[0];
        snapshot[i + 1] = source[4];
    }
}

inline bool MatchIa4Samples(const uint8_t* source, std::span<const uint8_t> snapshot)
{
    for (std::size_t i = 0; i < snapshot.size(); i += 2, source += 32) {
        if (snapshot[i] != source[0] || snapshot[i + 1] != source[4]) return false;
    }
    return true;
}
}
