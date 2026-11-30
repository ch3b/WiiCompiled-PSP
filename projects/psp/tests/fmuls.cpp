#include "isa/ppc_isa_float.h"
#include "isa/psp_exact_single_mul.h"

#include <cassert>
#include <cmath>
#include <random>

int main()
{
    unsigned hardwareCases = 0;
    const auto check = [&hardwareCases](double a, double c) {
        const double product = a * PpcForce25BitInline(c);
        const double reference = PpcForceSingleValueInline(product);
        double result;
        if (!PspTryMultiplyExactSingles(a, c, result)) return;
        ++hardwareCases;
        assert(PpcBitCastToU64Inline(result) == PpcBitCastToU64Inline(reference));
        assert(PpcBitCastToU64Inline(result) ==
               PpcBitCastToU64Inline(static_cast<double>(static_cast<float>(product))));
    };

    std::mt19937 random(0x505350);
    for (unsigned i = 0; i < 100000; ++i) {
        const auto a = PpcBitCastToFloatInline(static_cast<uint32_t>(random()));
        const auto c = PpcBitCastToFloatInline(static_cast<uint32_t>(random()));
        check(a, c);
        check(a, static_cast<double>(c) + 0x1p-40);
    }

    double result = 0;
    assert(PspTryMultiplyExactSingles(0x1p-126, 1.0, result) && result == 0x1p-126);
    assert(PspTryMultiplyExactSingles(-1.5, 2.0, result) && result == -3.0);
    assert(!PspTryMultiplyExactSingles(0x1p-126, 0.5, result));
    assert(!PspTryMultiplyExactSingles(1.0 + 0x1p-40, 2.0, result));
    assert(!PspTryMultiplyExactSingles(-0.0, 2.0, result));
    assert(hardwareCases > 50000);
}
