#pragma once

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

namespace ItemModelVisual {

// pow_bloc_dark: clamp(TEX0 + C1), followed by clamp(PREV + TEX1*C2).
// Both materials finish with TEX0 alpha times the authored K2 alpha.
inline uint32_t CompositePowTexel(uint32_t base, uint32_t highlight, unsigned blue)
{
    const auto channel = [](uint32_t rgba, unsigned shift) { return unsigned(rgba >> shift & 255u); };
    const auto mul = [](unsigned a, unsigned b) { return (a * b + 127) / 255; };
    const unsigned red = channel(base, 0);
    const unsigned green = std::min(255u, channel(base, 8) + channel(highlight, 8));
    const unsigned b = std::min(255u, channel(base, 16) + blue + mul(channel(highlight, 16), 33));
    return red | green << 8 | b << 16 | mul(channel(base, 24), 200) << 24;
}

struct PowTextureTap {
    int index;
    float fraction;
};

inline PowTextureTap PowTap(unsigned side, float coordinate)
{
    const float texel = coordinate * side - .5f;
    const int index = int(std::floor(texel));
    return {index, texel - index};
}

inline uint32_t SamplePowHighlight(const uint32_t* texels, unsigned side,
                                   PowTextureTap horizontal, PowTextureTap vertical)
{
    const auto [left, fx] = horizontal;
    const auto [top, fy] = vertical;
    const auto read = [&](int i, int j) {
        return texels[(unsigned(j) & (side - 1)) * side + (unsigned(i) & (side - 1))];
    };
    const uint32_t a = read(left, top), b = read(left + 1, top);
    const uint32_t c = read(left, top + 1), d = read(left + 1, top + 1);
    uint32_t rgba = 0;
    for (unsigned shift = 0; shift != 32; shift += 8) {
        const auto channel = [shift](uint32_t pixel) { return float(pixel >> shift & 255u); };
        const float upper = channel(a) + fx * (channel(b) - channel(a));
        const float lower = channel(c) + fx * (channel(d) - channel(c));
        rgba |= unsigned(upper + fy * (lower - upper) + .5f) << shift;
    }
    return rgba;
}

class PowMaterialAnimation {
public:
    struct Frame {
        std::array<uint8_t, 4> color;
        float scaleU, scaleV, rotation, translateU, translateV;
    };

    bool Load(const char* path)
    {
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen(path, "rb"), &std::fclose);
        Header header{};
        std::array<Frame, FrameCount> frames;
        if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
            std::memcmp(header.magic, "WCPMAT01", sizeof(header.magic)) ||
            header.count != FrameCount ||
            std::fread(frames.data(), sizeof(Frame), frames.size(), file.get()) != frames.size() ||
            std::fgetc(file.get()) != EOF || std::ferror(file.get()))
            return false;

        for (const auto& frame : frames) {
            if (!std::isfinite(frame.scaleU) || !std::isfinite(frame.scaleV) ||
                !std::isfinite(frame.rotation) || !std::isfinite(frame.translateU) ||
                !std::isfinite(frame.translateV))
                return false;
        }
        frames_ = frames;
        loaded_ = true;
        return true;
    }

    const Frame* Sample(unsigned elapsed) const
    {
        return loaded_ ? &frames_[elapsed % FrameCount] : nullptr;
    }

private:
    static constexpr unsigned FrameCount = 60;
    struct Header { char magic[8]; uint32_t count; };
    static_assert(sizeof(Header) == 12 && sizeof(Frame) == 24);
    std::array<Frame, FrameCount> frames_{};
    bool loaded_ = false;
};

}
