#pragma once

#include "race-log.h"

#include <pspgu.h>
#include <pspkernel.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

class RaceWipe {
    static constexpr unsigned MaskWidth = 8, MaskHeight = 256;
    static constexpr unsigned Duration = 180;

public:
    void Load()
    {
        auto* file = std::fopen("wipe.ui", "rb");
        if (!file) return;
        char magic[8];
        loaded_ = std::fread(magic, sizeof(magic), 1, file) == 1 &&
            std::memcmp(magic, "WCWIPE02", 8) == 0 &&
            std::fread(layout_, sizeof(layout_), 1, file) == 1 &&
            std::fread(offsets_, sizeof(offsets_), 1, file) == 1 &&
            std::fread(mask_, sizeof(mask_), 1, file) == 1 && std::fgetc(file) == EOF;
        std::fclose(file);
        if (!loaded_) return;
        for (const auto v : layout_) loaded_ &= std::isfinite(v) && v > 0 && v <= 2;
        for (const auto v : offsets_) loaded_ &= std::isfinite(v) && std::abs(v) <= 1.001f;
        sceKernelDcacheWritebackRange(mask_, sizeof(mask_));
    }

    void Step(bool falling, unsigned raceMs)
    {
        if (!loaded_) return;
        // 80573ED4 starts at 90 ticks to the checkpoint snap. The native
        // FallBoundary starts a 130-tick countdown before flagging InRespawn.
        if (falling) ++fallTicks_;
        else fallTicks_ = 0;
        if (fallTicks_ == 130 - 90) {
            age_ = 0;
            RaceLog("lakitu-wipe-start race_ms=%u\n", raceMs);
        }
        if (age_ < Duration && ++age_ == Duration)
            RaceLog("lakitu-wipe-end race_ms=%u\n", raceMs);
    }

    void Draw(float screenWidth, float screenHeight) const
    {
        if (age_ >= Duration) return;
        struct Vertex { float u, v, x, y, z; };
        auto* v = static_cast<Vertex*>(sceGuGetMemory(2 * sizeof(Vertex)));
        // The supplied WiiCompiled dynamic EGG canvas expands only the
        // horizontal axis above 16:9 and only the vertical axis below it.
        constexpr float WidescreenAspect = 16.f / 9.f;
        const float aspectFactor = screenWidth / (screenHeight * WidescreenAspect);
        const float width = screenWidth * layout_[0] / std::max(1.f, aspectFactor);
        const float height = screenHeight * layout_[1] * std::min(1.f, aspectFactor);
        const float top = (screenHeight - height) * .5f;
        const float offset = (1.f - layout_[2]) * .5f - offsets_[age_];
        const float left = (screenWidth - width) * .5f;
        v[0] = {0, MaskHeight * offset, left, top, 0};
        v[1] = {MaskWidth, MaskHeight * (offset + layout_[2]), left + width, top + height, 0};
        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, MaskWidth, MaskHeight, MaskWidth, mask_);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, nullptr, v);
    }

private:
    alignas(64) unsigned short mask_[MaskWidth * MaskHeight]{};
    float layout_[3]{}, offsets_[Duration + 1]{};
    unsigned fallTicks_ = 0, age_ = Duration;
    bool loaded_ = false;
};
