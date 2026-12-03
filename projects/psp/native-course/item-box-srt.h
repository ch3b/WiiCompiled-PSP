#pragma once

#include <array>

namespace ItemBoxVisual {

struct TextureTransform { float scale, offsetS, offsetT; };
struct TextureKey { float frame, value, tangent; };

template <std::size_t Count>
float SampleTextureKeys(const std::array<TextureKey, Count>& keys, float frame)
{
    for (unsigned i = 1; i < Count; ++i) {
        const auto& a = keys[i - 1];
        const auto& b = keys[i];
        if (frame > b.frame) continue;
        const float span = b.frame - a.frame;
        const float t = (frame - a.frame) / span;
        const float delta = b.value - a.value;
        return a.value + t * delta + t * (t - 1.f) *
            ((t - 1.f) * (span * a.tangent - delta) + t * (span * b.tangent - delta));
    }
    return keys.back().value;
}

// Wii matrix mode 2, rotation zero (8006CE90).
constexpr TextureTransform DirectTransform(float scale, float s, float t)
{
    return {scale, .5f - scale * (.5f + s), .5f + scale * (t - .5f)};
}

inline TextureTransform InnerTexture(unsigned tick)
{
    // itembox.brres SRT0 "itembox", mat_boxin texture 0.
    constexpr std::array<TextureKey, 2> Translation{{
        {0.0f, 0.0f, 0.006666999775916338f},
        {300.0f, 2.0f, 0.006666999775916338f}
    }};
    const float translate = SampleTextureKeys(Translation, float(tick % 300));
    return DirectTransform(0.5f, translate, translate);
}

inline TextureTransform QuestionTexture(unsigned tick)
{
    // itembox.brres SRT0 "itembox", mat_question texture 0.
    constexpr std::array<TextureKey, 7> Translation{{
        {0.0f, -0.10000000149011612f, 0.0f},
        {50.0f, 0.10000000149011612f, 0.0f},
        {100.0f, -0.10000000149011612f, 0.0f},
        {150.0f, 0.10000000149011612f, 0.0f},
        {200.0f, -0.10000000149011612f, 0.0f},
        {250.0f, 0.10000000149011612f, 0.0f},
        {300.0f, -0.10000000149011612f, 0.0f}
    }};
    return DirectTransform(1.15f, 0.f, SampleTextureKeys(Translation, float(tick % 300)));
}

}
