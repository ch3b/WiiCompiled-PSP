#pragma once

#include <pspgu.h>
#include <pspkernel.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "item-pickup-resource.h"

namespace ItemPickup {

class PickupAtlas {
public:
    struct UV { float left, top, right, bottom; };

    bool Load(const char* path)
    {
        loaded_ = false;
        auto* file = std::fopen(path, "rb");
        if (!file) return false;
        Header header{};
        const bool valid = std::fread(&header, sizeof(header), 1, file) == 1 &&
            std::memcmp(header.magic, "WCRFX001", 8) == 0 &&
            header.width == Width && header.height == Height && header.count == RegionCount &&
            header.pixels == PixelOffset;
        std::array<Region, RegionCount> regions{};
        loaded_ = valid && std::fread(regions.data(), sizeof(Region), regions.size(), file) == regions.size() &&
            std::fseek(file, header.pixels, SEEK_SET) == 0 &&
            std::fread(pixels_.data(), sizeof(uint16_t), pixels_.size(), file) == pixels_.size() &&
            std::fgetc(file) == EOF;
        std::fclose(file);
        // The packer assigns these two indices to the original itemBox1
        // and rk_firechip images. Check dimensions and complete bounds.
        loaded_ = loaded_ && regions[0].width == 64 && regions[0].height == 64 &&
            regions[1].width == 8 && regions[1].height == 16;
        for (unsigned i = 0; loaded_ && i < pickup_.size(); ++i) {
            const auto& region = regions[i];
            loaded_ = unsigned(region.x) + region.width <= Width && unsigned(region.y) + region.height <= Height;
            if (loaded_) pickup_[i] = {
                (region.x + .5f) / Width, (region.y + .5f) / Height,
                (region.x + region.width - .5f) / Width, (region.y + region.height - .5f) / Height,
            };
        }
        if (loaded_) sceKernelDcacheWritebackRange(pixels_.data(), sizeof(pixels_));
        return loaded_;
    }

    bool Bind() const
    {
        if (!loaded_) return false;
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_TRUE);
        sceGuTexImage(0, Width, Height, Width, pixels_.data());
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexScale(1.f, 1.f);
        sceGuTexOffset(0.f, 0.f);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        return true;
    }

    UV RegionFor(EmitterKind kind) const { return pickup_[kind == EmitterKind::Chips ? 1 : 0]; }

private:
    static constexpr unsigned Width = 128, Height = 128, RegionCount = 7, PixelOffset = 128;
    struct Header { char magic[8]; uint16_t width, height, count, pixels; };
    struct Region { uint16_t x, y, width, height; };
    static_assert(sizeof(Header) == 16 && sizeof(Region) == 8);
    std::array<UV, 2> pickup_{};
    alignas(64) std::array<uint16_t, Width * Height> pixels_{};
    bool loaded_ = false;
};

}
