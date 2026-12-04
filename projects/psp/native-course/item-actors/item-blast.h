#pragma once

#include <algorithm>
#include <cstdint>

namespace KartItem {

struct ExpandingItemBlast {
    unsigned age = 0;
    float scale = 1.f;
    uint16_t reacted = 0;

    // ObjBomb (807A4734) and ObjKouraTogezo (807AE34C) load the
    // same normal GP scale limit and increment into their growth loops.
    constexpr bool Advance()
    {
        ++age;
        scale = std::min(36.f, scale + 3.12f);
        return age <= 85;
    }

    constexpr bool CanHit(unsigned racer) const
    {
        return age < 30 && !(reacted & (1u << racer));
    }

    constexpr void MarkHit(unsigned racer) { reacted |= uint16_t(1u << racer); }
};

}
