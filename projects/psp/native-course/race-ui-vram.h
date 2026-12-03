#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <malloc.h>

struct RaceUiVram {
    uintptr_t base;
    unsigned next;
    unsigned limit;

    uint16_t* Allocate(unsigned bytes)
    {
        const auto start = (next + 63u) & ~63u;
        if (!base || start > limit || bytes > limit - start) return nullptr;
        next = start + bytes;
        return reinterpret_cast<uint16_t*>(base + start);
    }
};

inline uint16_t* AllocateRaceUiTexture(RaceUiVram* vram, unsigned bytes)
{
    return vram ? vram->Allocate(bytes) : static_cast<uint16_t*>(memalign(64, bytes));
}

inline bool ReadRaceUiTexture(std::FILE* file, uint16_t* texture, unsigned bytes, bool inVram)
{
    if (!texture) return false;
    if (!inVram) return std::fread(texture, bytes, 1, file) == 1;
    auto* out = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(texture) | 0x40000000u);
    std::array<uint8_t, 512> block;
    for (unsigned offset = 0; offset < bytes;) {
        const auto count = std::min<unsigned>(bytes - offset, block.size());
        if (std::fread(block.data(), 1, count, file) != count) return false;
        std::memcpy(out + offset, block.data(), count);
        if (std::memcmp(out + offset, block.data(), count)) return false;
        offset += count;
    }
    return true;
}
