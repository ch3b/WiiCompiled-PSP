#pragma once

#include <algorithm>
#include <cstdint>

namespace ItemTev {

struct Operation { uint8_t op, bias, scale, clamp, destination; };

// Integer add/subtract stage from the WiiCompiled GX combiner.
// A through C are unsigned byte inputs. D can carry a signed register.
constexpr int Apply(Operation op, int a, int b, int c, int d)
{
    if (op.bias) d += op.bias == 1 ? 128 : -128;
    int interpolated = a * 256 + (b - a) * (c + (c >> 7));
    if (op.scale < 3) {
        d *= 1 << op.scale;
        interpolated = interpolated * (1 << op.scale) + (op.op ? 127 : 128);
    }
    const int mix = interpolated >> 8;
    int value = d + (op.op ? -mix : mix);
    if (op.scale == 3) value >>= 1;
    return op.clamp ? std::clamp(value, 0, 255) : std::clamp(value, -1024, 1023);
}

}
