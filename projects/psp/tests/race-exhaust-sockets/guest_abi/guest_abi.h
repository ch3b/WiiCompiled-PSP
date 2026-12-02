#pragma once
#include "isa/ppc_isa_cr.h"
#include "isa/ppc_isa_int.h"
#include "isa/ppc_isa_float.h"

#include <array>
#include <bit>
#include <cassert>

extern "C" void func_8022FF98(CpuContext*);
extern "C" void func_8019A91C(CpuContext*);
extern "C" void func_80199D64(CpuContext*);
extern "C" void func_802303F8(CpuContext*);
extern "C" void func_80230410(CpuContext*);
extern "C" void func_8022F860(CpuContext*);
extern "C" void func_8022F86C(CpuContext*);
extern "C" void func_80085110(CpuContext*);
extern "C" void func_80085180(CpuContext*);

#define MKW_STATIC_TRANSLATED_CALL(address, name, ctx) name(ctx)

template<std::uint32_t Address>
void InvokeDirectCpu(CpuContext* ctx)
{
    static_assert(Address == 0x8022FF98u);
    func_8022FF98(ctx);
}

namespace MemoryInline {
inline std::array<uint8_t, (1u << 24)> ram;
inline uint8_t FlatRead8(uint32_t addr) { return ram[addr & 0xffffffu]; }
inline uint16_t FlatRead16(uint32_t addr) {
    return (uint16_t(FlatRead8(addr)) << 8) | FlatRead8(addr + 1);
}
inline void FlatWriteRam16(uint32_t addr, uint16_t word) {
    ram[addr & 0xffffffu] = word >> 8;
    ram[(addr + 1) & 0xffffffu] = word;
}
inline uint32_t FlatRead32(uint32_t addr) {
    uint32_t word = 0;
    for (unsigned i = 0; i < 4; ++i)
        word = (word << 8) | FlatRead8(addr + i);
    return word;
}
inline void FlatWriteRam32(uint32_t addr, uint32_t word) {
    for (unsigned i = 0; i < 4; ++i)
        ram[(addr + i) & 0xffffffu] = word >> (24 - i * 8);
}
inline float FlatReadFloat32(uint32_t addr) { return std::bit_cast<float>(FlatRead32(addr)); }
inline double FlatReadFloat64(uint32_t addr) {
    return std::bit_cast<double>((uint64_t(FlatRead32(addr)) << 32) | FlatRead32(addr + 4));
}
inline void FlatWriteRamFloat32(uint32_t addr, float value) {
    FlatWriteRam32(addr, std::bit_cast<uint32_t>(value));
}
inline void FlatWriteFloat32(uint32_t addr, float value) { FlatWriteRamFloat32(addr, value); }
inline void FlatWriteRamFloat64(uint32_t addr, double value) {
    const auto word = std::bit_cast<uint64_t>(value);
    FlatWriteRam32(addr, word >> 32);
    FlatWriteRam32(addr + 4, word);
}
inline uint8_t* ResolveRangeHost(uint32_t, unsigned, unsigned, bool, bool) { return nullptr; }
inline uint8_t ReadResolved8(uint8_t*, unsigned, uint32_t addr) { return FlatRead8(addr); }
inline uint32_t ReadResolved32(uint8_t*, unsigned, uint32_t addr) { return FlatRead32(addr); }
inline float ReadResolvedFloat32(uint8_t*, unsigned, uint32_t addr) { return FlatReadFloat32(addr); }
inline double ReadResolvedFloat64(uint8_t*, unsigned, uint32_t addr) { return FlatReadFloat64(addr); }
inline void WriteResolved32(uint8_t*, unsigned, uint32_t addr, uint32_t value) {
    FlatWriteRam32(addr, value);
}
inline void WriteResolvedFloat32(uint8_t*, unsigned, uint32_t addr, float value) {
    FlatWriteRamFloat32(addr, value);
}
struct UnresolvedPair { bool valid = false; uint32_t first = 0, second = 0; };
inline UnresolvedPair ReadResolvedPair32(uint8_t*, unsigned) { return {}; }
inline bool WriteResolvedPair32(uint8_t*, unsigned, uint64_t) { return false; }
}

template<unsigned W, unsigned I>
double PPC_PsqLGqrInline(CpuContext*, uint32_t gqr, uint32_t addr)
{
    assert(gqr == 0);
    return PpcPackPairedInline(MemoryInline::FlatReadFloat32(addr),
                               W ? 1.0f : MemoryInline::FlatReadFloat32(addr + 4));
}

template<unsigned W, unsigned I>
void PPC_PsqStGqrInline(CpuContext*, uint32_t gqr, uint32_t addr, double value)
{
    assert(gqr == 0);
    MemoryInline::FlatWriteRamFloat32(addr, PpcGetPs0Inline(value));
    if constexpr (!W)
        MemoryInline::FlatWriteRamFloat32(addr + 4, PpcGetPs1Inline(value));
}

template<unsigned W, unsigned I>
void PPC_PsqStStackInline(CpuContext* cpu, uint32_t addr, double value)
{
    if constexpr (I == 3) {
        assert(W);
        MemoryInline::FlatWriteRam16(addr, static_cast<uint16_t>(PpcGetPs0Inline(value)));
    } else {
        PPC_PsqStGqrInline<W, I>(cpu, 0, addr, value);
    }
}

template<unsigned W, unsigned I>
double PPC_PsqLStackInline(CpuContext*, uint32_t addr)
{
    static_assert(W == 1 && I == 3);
    return PpcPackPairedInline(MemoryInline::FlatRead16(addr), 1.0f);
}
