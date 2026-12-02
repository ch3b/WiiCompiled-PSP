#include "CpuRaceInput.hh"

#include "isa/ppc_isa_float.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using Kinoko::System::CpuRawHorizontalStick;

int main() {
    unsigned compared = 0;
    const auto check = [&](float value) {
        constexpr float center = 7.0f;
        const auto fromSource = static_cast<std::uint8_t>(
                PPC_FprLowWordInline(PPC_Fctiwz(center)) +
                PPC_FprLowWordInline(PPC_Fctiwz(PpcFmulsInline(center, value))));
        if (CpuRawHorizontalStick(value) != fromSource) {
            std::fprintf(stderr, "Mismatch at %a\n", static_cast<double>(value));
            std::abort();
        }
        ++compared;
    };
    for (int i = -121; i <= 121; ++i) {
        const float angle = float(i) / 7.0f;
        check(std::nextafter(angle, -INFINITY));
        check(angle);
        check(std::nextafter(angle, INFINITY));
    }
    for (std::uint32_t bits = 0x10; bits < 0xfff00000; bits += 16381) {
        check(std::bit_cast<float>(bits));
    }
    for (float value : {-INFINITY, -0x1p31f / 7.0f, -0.0f, 0.0f, 0x1p31f / 7.0f, INFINITY, NAN}) {
        check(value);
    }
    std::printf("%u horizontal stick values match the supplied quantizer\n", compared);
}
