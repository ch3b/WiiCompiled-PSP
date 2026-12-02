#pragma once

#include <cstdint>

namespace PspFrameSurfaces {
constexpr unsigned Count = 3;
constexpr int None = -1;

constexpr int Index(uintptr_t address, uintptr_t base, uintptr_t bytesPerSurface) noexcept
{
    // The display and GE may report either alias for the same physical page.
    constexpr uintptr_t addressMask = 0x1fffffffu;
    const auto physical = address & addressMask;
    const auto first = base & addressMask;
    if (!bytesPerSurface || physical < first) return None;
    const auto offset = physical - first;
    return offset / bytesPerSurface < Count ? int(offset / bytesPerSurface) : None;
}

constexpr int Acquire(unsigned preferred, int scanning, int scheduled, int staged) noexcept
{
    for (unsigned i = 0; i < Count; ++i) {
        const int candidate = (preferred + i) % Count;
        if (candidate != scanning && candidate != scheduled && candidate != staged)
            return candidate;
    }
    return None;
}
}
