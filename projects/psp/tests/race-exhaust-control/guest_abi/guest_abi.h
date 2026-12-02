#pragma once

#include "isa/ppc_isa_cr.h"
#include "isa/ppc_isa_int.h"
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>

// The final follow-up helper runs after the commands this oracle observes.
#define MKW_STATIC_TRANSLATED_CALL(address, name, ctx) \
    static_assert(address == 0x8069C040u)

struct CpuContext {
    std::uint32_t gpr[32]{}, cr = 0, lr = 0, ctr = 0, xer = 0;
};


namespace MemoryInline {
inline std::array<std::uint8_t, 65536> ram;
inline std::uint8_t FlatRead8(std::uint32_t address) { return ram[address & 65535]; }
inline std::uint16_t FlatRead16(std::uint32_t a) { return FlatRead8(a) << 8 | FlatRead8(a+1); }
inline std::uint32_t FlatRead32(std::uint32_t a) { return std::uint32_t(FlatRead16(a)) << 16 | FlatRead16(a+2); }
inline void FlatWrite8(std::uint32_t address, std::uint8_t value) { ram[address & 65535] = value; }
inline void FlatWrite16(std::uint32_t a, std::uint16_t w) { FlatWrite8(a,w>>8); FlatWrite8(a+1,w); }
inline void FlatWriteRam32(std::uint32_t a, std::uint32_t w) { FlatWrite16(a,w>>16); FlatWrite16(a+2,w); }
}

namespace Oracle {
constexpr std::uint32_t EmitterBase = 0x5000, EmitterStride = 0x100;
inline std::uint8_t createPulse = 0, killContinuous = 0;
inline bool updateContinuous = false;
}

inline void InvokeIndirectCpu(std::uint32_t, CpuContext* cpu) {
    if (cpu->lr == 0x8069BD28u || cpu->lr == 0x8069BDBCu) {
        const auto slot = (cpu->gpr[3] - Oracle::EmitterBase) / Oracle::EmitterStride;
        if (cpu->lr == 0x8069BD28u && slot >= 4 && slot < 8) Oracle::createPulse |= 1u << (slot-4);
        else if (cpu->lr == 0x8069BDBCu && slot < 4) Oracle::killContinuous |= 1u << slot;
        else std::abort();
    }
}

template<std::uint32_t Address>
void InvokeDirectCpu(CpuContext*) {
    static_assert(Address == 0x806A3D48u);
    Oracle::updateContinuous = true;
}
