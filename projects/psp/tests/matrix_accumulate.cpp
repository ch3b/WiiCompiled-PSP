#include "psp_matrix_math.h"

#include <cassert>
#include <cfenv>
#include <limits>

int main()
{
    constexpr float infinity = std::numeric_limits<float>::infinity();
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float subnormal = std::numeric_limits<float>::denorm_min();
    constexpr float values[]{0, -0.0f, 1, -1, 2.25f, -3.5f, infinity, -infinity, nan,
                             subnormal, -subnormal, std::numeric_limits<float>::min(),
                             std::numeric_limits<float>::max()};
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        assert(std::fesetround(mode) == 0);
        for (const float lhs : values) {
            for (const float rhs : values) {
                for (const float sum : values) {
                    const float expected = std::fmaf(lhs, rhs, sum);
                    const float result = PspMatrix::AccumulateProduct(lhs, rhs, sum);
                    if (std::isnan(expected)) {
                        assert(std::isnan(result));
                    } else {
                        assert(std::bit_cast<uint32_t>(expected) == std::bit_cast<uint32_t>(result));
                    }
                }
            }
        }
    }
    assert(std::fesetround(FE_TONEAREST) == 0);
}
