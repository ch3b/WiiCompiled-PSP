#pragma once
#include <bit>
#include <cstdint>
#include "isa/ppc_isa_context_state.h"

#define MKW_RESTRICT __restrict

inline uint32_t PpcRotl32Inline(uint32_t value, uint32_t shift)
{
    return std::rotl(value, static_cast<int>(shift & 31));
}

namespace MemoryInline {
uint32_t FlatRead32(uint32_t address);
}
