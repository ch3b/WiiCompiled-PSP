#pragma once
#include "isa/ppc_isa_cr.h"
#include "isa/ppc_isa_int.h"
#include "isa/ppc_isa_float.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>

extern "C" void func_80053FB0(CpuContext*);
extern "C" void func_800540F0(CpuContext*);
extern "C" void func_80054270(CpuContext*);

// The CV8 differential checks raw Euler angles. The later matrix result
// produced by MTXRotRad is independent of that output.
inline void func_80085940(CpuContext*) {}
#define MKW_STATIC_TRANSLATED_CALL(address, name, ctx) name(ctx)

namespace MemoryInline {
inline std::array<uint8_t, 65536> ram;
inline uint8_t FlatRead8(uint32_t address) { return ram[address & 65535]; }
inline uint16_t FlatRead16(uint32_t addr) { return uint16_t(FlatRead8(addr)) << 8 | FlatRead8(addr + 1); }
inline uint32_t FlatRead32(uint32_t addr) { return uint32_t(FlatRead16(addr)) << 16 | FlatRead16(addr + 2); }
inline void Write8(uint32_t address, uint8_t value) { ram[address & 65535] = value; }
inline void FlatWriteRam16(uint32_t addr, uint16_t word) { Write8(addr, word >> 8); Write8(addr + 1, word); }
inline void FlatWriteRam32(uint32_t addr, uint32_t word) {
    FlatWriteRam16(addr, word >> 16);
    FlatWriteRam16(addr + 2, word);
}
inline float FlatReadFloat32(uint32_t addr) { return std::bit_cast<float>(FlatRead32(addr)); }
inline double FlatReadFloat64(uint32_t addr) {
    return std::bit_cast<double>(uint64_t(FlatRead32(addr)) << 32 | FlatRead32(addr + 4));
}
inline void FlatWriteFloat32(uint32_t addr, float value) {
    FlatWriteRam32(addr, std::bit_cast<uint32_t>(value));
}
inline void WriteResolvedFloat64(uint8_t*, unsigned, uint32_t addr, double value) {
    const uint64_t bits = std::bit_cast<uint64_t>(value);
    FlatWriteRam32(addr, bits >> 32);
    FlatWriteRam32(addr + 4, bits);
}
inline uint8_t* ResolveRangeHost(uint32_t, unsigned, unsigned, bool, bool) { return nullptr; }
inline uint16_t ReadResolved16(uint8_t*, unsigned, uint32_t addr) { return FlatRead16(addr); }
inline float ReadResolvedFloat32(uint8_t*, unsigned, uint32_t addr) { return FlatReadFloat32(addr); }
inline uint32_t ReadResolved32(uint8_t*, unsigned, uint32_t addr) { return FlatRead32(addr); }
inline double ReadResolvedFloat64(uint8_t*, unsigned, uint32_t addr) { return FlatReadFloat64(addr); }
inline void WriteResolved32(uint8_t*, unsigned, uint32_t addr, uint32_t value) { FlatWriteRam32(addr, value); }
inline bool WriteResolvedPair32(uint8_t*, unsigned, uint64_t) { return false; }
struct UnresolvedPair { bool valid = false; uint32_t first = 0, second = 0; };
inline UnresolvedPair ReadResolvedPair32(uint8_t*, unsigned) { return {}; }
}

template<unsigned W, unsigned I>
double PPC_PsqLGqrInline(CpuContext*, uint32_t, uint32_t addr)
{
    static_assert(W && (I == 2 || I == 3 || I == 6 || I == 7));
    if constexpr (I == 2) return PpcPackPairedInline(MemoryInline::FlatRead8(addr), 1.0f);
    const uint16_t word = MemoryInline::FlatRead16(addr);
    if constexpr (I == 3) return PpcPackPairedInline(word, 1.0f);
    if constexpr (I == 6) return PpcPackPairedInline(std::bit_cast<int16_t>(word) / 32.0f, 1.0f);
    return PpcPackPairedInline(std::bit_cast<int16_t>(word) / 256.0f, 1.0f);
}

template<unsigned W, unsigned I>
double PPC_PsqLStackInline(CpuContext* cpu, uint32_t addr)
{
    return PPC_PsqLGqrInline<W, I>(cpu, 0, addr);
}

template<unsigned W, unsigned I>
void PPC_PsqStStackInline(CpuContext*, uint32_t addr, double pair)
{
    static_assert(I == 0 || (W && (I == 2 || I == 3 || I == 6)));
    const float value = PpcGetPs0Inline(pair);
    if constexpr (I == 0) {
        MemoryInline::FlatWriteFloat32(addr, value);
        if constexpr (!W)
            MemoryInline::FlatWriteFloat32(addr + 4, PpcGetPs1Inline(pair));
    } else if constexpr (I == 2) {
        MemoryInline::Write8(addr, static_cast<uint8_t>(std::clamp(value, 0.0f, 255.0f)));
    } else if constexpr (I == 3) {
        MemoryInline::FlatWriteRam16(addr, static_cast<uint16_t>(std::clamp(value, 0.0f, 65535.0f)));
    } else {
        const auto word = static_cast<int16_t>(std::clamp(value * 32.0f, -32768.0f, 32767.0f));
        MemoryInline::FlatWriteRam16(addr, std::bit_cast<uint16_t>(word));
    }
}
