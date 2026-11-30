#include "isa/ppc_isa_float.h"
#include "isa/ppc_isa_cr.h"
#include "isa/psp_exact_single_mul.h"

#include <cassert>
#include <cmath>
#include <random>

int main()
{
    const auto checkCompare = [](uint32_t a, uint32_t b) {
        uint32_t reference = 0x12345678, result = reference;
        SetCRFloatResident(reference, 3, PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(a)),
                          PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(b)));
        SetCRSingleBitsResident(result, 3, a, b);
        assert(result == reference);
    };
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

    unsigned loadedCases = 0;
    const auto checkLoaded = [&loadedCases](uint32_t a, uint32_t c) {
        double result;
        if (!PspTryMultiplyLoadedSingles(a, c, result)) return;
        ++loadedCases;
        const double wideA = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(a));
        const double wideC = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(c));
        const double reference = PpcForceSingleValueInline(wideA * PpcForce25BitInline(wideC));
        assert(PpcBitCastToU64Inline(result) == PpcBitCastToU64Inline(reference));
    };

    std::mt19937 random(0x505350);
    for (unsigned i = 0; i < 100000; ++i) {
        const auto a = PpcBitCastToFloatInline(static_cast<uint32_t>(random()));
        const auto c = PpcBitCastToFloatInline(static_cast<uint32_t>(random()));
        checkLoaded(PpcBitCastToU32Inline(a), PpcBitCastToU32Inline(c));
        checkCompare(PpcBitCastToU32Inline(a), PpcBitCastToU32Inline(c));
        check(a, c);
        check(a, static_cast<double>(c) + 0x1p-40);
    }

    double result = 0;
    assert(PspTryMultiplyExactSingles(0x1p-126, 1.0, result) && result == 0x1p-126);
    assert(PspTryMultiplyExactSingles(-1.5, 2.0, result) && result == -3.0);
    assert(!PspTryMultiplyExactSingles(0x1p-126, 0.5, result));
    assert(!PspTryMultiplyExactSingles(1.0 + 0x1p-40, 2.0, result));
    assert(!PspTryMultiplyExactSingles(-0.0, 2.0, result));
    constexpr uint32_t edges[] = {
        0, 0x80000000, 1, 0x007fffff, 0x00800000, 0x3f000000, 0x3f800000,
        0x7f7fffff, 0x7f800000, 0x7fc00000,
    };
    for (uint32_t a : edges)
        for (uint32_t c : edges) {
            checkLoaded(a, c);
            checkCompare(a, c);
            checkCompare(a ^ 0x80000000u, c);
        }
    assert(loadedCases > 50000);
    assert(!PspTryMultiplyLoadedSingles(0x00800000, 0x3f000000, result));
    assert(!PspTryMultiplyLoadedSingles(0, 0x7f800000, result));
    assert(PspTryMultiplyLoadedSingles(0x80000000, 0x3f800000, result) && std::signbit(result));
    assert(hardwareCases > 50000);
}
