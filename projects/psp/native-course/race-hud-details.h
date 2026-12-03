#pragma once

#include <pspgu.h>
#include <pspkernel.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <malloc.h>
#include "race-ui-vram.h"

class RaceHudDetails {
public:
    ~RaceHudDetails() { if (!borrowed_) free(pixels_); }

    // The base HUD loader can read its original package without this extension.
    bool Load(std::FILE* file, RaceUiVram* vram = nullptr)
    {
        char magic[8];
        const auto bytesRead = std::fread(magic, 1, sizeof(magic), file);
        if (bytesRead == 0 && std::feof(file)) return true;
        if (bytesRead != sizeof(magic) || std::memcmp(magic, "WCRHUDX1", sizeof(magic)) != 0 ||
            std::fread(&layout_, sizeof(layout_), 1, file) != 1 ||
            std::fread(regions_, sizeof(Region), std::size(regions_), file) != std::size(regions_) ||
            std::fread(alpha_, sizeof(alpha_), 1, file) != 1)
            return false;
        if (!std::isfinite(layout_.mapU) || !std::isfinite(layout_.mapV) ||
            !std::isfinite(layout_.cosine) || !std::isfinite(layout_.sine) ||
            !std::isfinite(layout_.nameX) || !std::isfinite(layout_.nameY) ||
            !std::isfinite(layout_.lineX) || !std::isfinite(layout_.lineY) ||
            !(layout_.markerW > 0 && layout_.markerW < 64 && layout_.markerH > 0 && layout_.markerH < 32 &&
              layout_.lineW > 0 && layout_.lineW < 256 && layout_.lineH > 0 && layout_.lineH < 32))
            return false;
        for (const auto& r : regions_)
            if (!r.w || !r.h || r.x + r.w > AtlasWidth || r.y + r.h > AtlasHeight) return false;

        constexpr unsigned bytes = AtlasWidth * AtlasHeight * sizeof(uint16_t);
        borrowed_ = bool(vram);
        pixels_ = AllocateRaceUiTexture(vram, bytes);
        if (!pixels_) return !vram;
        if (!ReadRaceUiTexture(file, pixels_, bytes, borrowed_)) return false;
        if (!borrowed_) sceKernelDcacheWritebackRange(pixels_, bytes);
        return true;
    }

    void DrawStart(float originX, float originY, float scale) const
    {
        if (!pixels_) return;
        const auto& r = regions_[0];
        const float cx = originX + layout_.mapU * scale;
        const float cy = originY + layout_.mapV * scale;
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
        for (unsigned i = 0; i < 4; ++i) {
            const bool right = i & 1, bottom = i & 2;
            const float dx = (right ? .5f : -.5f) * layout_.markerW;
            const float dy = (bottom ? .5f : -.5f) * layout_.markerH;
            vertices[i] = {float(r.x + (right ? r.w : 0)), float(r.y + (bottom ? r.h : 0)), 0xffffffff,
                           cx + dx * layout_.cosine - dy * layout_.sine,
                           cy + dx * layout_.sine + dy * layout_.cosine, 0};
        }
        Bind();
        sceGuDisable(GU_CULL_FACE);
        sceGuDrawArray(GU_TRIANGLE_STRIP, VertexFormat, 4, nullptr, vertices);
    }

    void DrawName(unsigned driver, float x, float y, bool visible)
    {
        if (!pixels_ || driver >= Drivers) return;
        if (visible) {
            nameX_ = x;
            nameY_ = y;
            fade_ = std::min(fade_ + 1, FadeFrames - 1);
        } else if (fade_) {
            --fade_;
        }
        if (!alpha_[fade_]) return;

        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
        unsigned n = 0;
        const uint32_t color = 0xffffff | (uint32_t(alpha_[fade_]) << 24);
        const auto quad = [&](Region r, float left, float top, float w, float h) {
            vertices[n++] = {float(r.x), float(r.y), color, left, top, 0};
            vertices[n++] = {float(r.x + r.w), float(r.y + r.h), color, left + w, top + h, 0};
        };
        const auto& title = regions_[2 + driver];
        quad(regions_[1], nameX_ + layout_.lineX, nameY_ - layout_.lineY, layout_.lineW, layout_.lineH);
        quad(title, nameX_ + layout_.nameX - title.w * .5f,
             nameY_ + layout_.nameY - title.h * .5f, title.w, title.h);
        Bind();
        sceGuDrawArray(GU_SPRITES, VertexFormat, n, nullptr, vertices);
    }

private:
    static constexpr unsigned AtlasWidth = 256, AtlasHeight = 128, FadeFrames = 31, Drivers = 24;
    static constexpr unsigned VertexFormat =
        GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D;
    struct Vertex { float u, v; uint32_t color; float x, y, z; };
    struct Region { uint16_t x, y, w, h; };
    struct Layout {
        float mapU, mapV, cosine, sine, markerW, markerH;
        float nameX, nameY, lineX, lineY, lineW, lineH;
    };

    void Bind() const
    {
        sceGuTexImage(0, AtlasWidth, AtlasHeight, AtlasWidth, pixels_);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    }

    Layout layout_{};
    Region regions_[Drivers + 2]{};
    uint8_t alpha_[FadeFrames]{};
    uint16_t* pixels_ = nullptr;
    bool borrowed_ = false;
    unsigned fade_ = 0;
    float nameX_ = 0, nameY_ = 0;
};
