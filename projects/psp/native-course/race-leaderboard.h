#pragma once

#include <pspgu.h>
#include <pspkernel.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

class RaceLeaderboard {
public:
    struct Row {
        unsigned driver, rank, racePoints, cupPoints;
    };

    ~RaceLeaderboard() { free(pixels_); }
    bool Available() const { return pixels_ != nullptr; }

    bool Load(long offset)
    {
        if (offset <= 0) return false;
        auto* file = fopen("pause.ui", "rb");
        if (!file) return false;
        char magic[8];
        const bool header = fseek(file, offset, SEEK_SET) == 0 &&
            fread(magic, sizeof(magic), 1, file) == 1 &&
            std::memcmp(magic, "WCGPRSL1", sizeof(magic)) == 0 &&
            fread(rowY_, sizeof(rowY_), 1, file) == 1 &&
            fread(&portrait_, sizeof(portrait_), 1, file) == 1 &&
            fread(columns_, sizeof(columns_), 1, file) == 1 &&
            fread(regions_, sizeof(regions_), 1, file) == 1;
        if (!header || !ValidLayout()) {
            fclose(file);
            return false;
        }
        constexpr unsigned bytes = Width * Height * sizeof(uint16_t);
        auto* pixels = static_cast<uint16_t*>(memalign(64, bytes));
        const bool read = pixels && fread(pixels, bytes, 1, file) == 1;
        fclose(file);
        if (!read) {
            free(pixels);
            return false;
        }
        sceKernelDcacheWritebackRange(pixels, bytes);
        pixels_ = pixels;
        return true;
    }

    void Draw(const Row* rows, unsigned count) const
    {
        struct Vertex { float u, v, x, y, z; };
        // Portrait, name, rank, the two point values (including plus), and pts.
        constexpr unsigned SpritesPerRow = 9;
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(2 * count * SpritesPerRow * sizeof(Vertex)));
        unsigned used = 0;
        const auto sprite = [&](Region r, float x, float y, float w, float h) {
            vertices[used++] = {float(r.x), float(r.y), x, y, 0};
            vertices[used++] = {float(r.x + r.w), float(r.y + r.h), x + w, y + h, 0};
        };
        const auto caption = [&](const Column& p, float y, unsigned id) {
            const auto r = regions_[id];
            const float w = r.w * p.sx, h = r.h * p.sy;
            sprite(r, p.x - w * p.align, y + p.y - h * .5f, w, h);
        };
        const auto points = [&](const Column& p, float y, unsigned value, bool plus) {
            const unsigned ids[]{Plus, Digit + (value / 10 % 10), Digit + (value % 10)};
            const unsigned begin = value >= 10 ? 1 : 2;
            const auto advance = [&](unsigned i) { return (regions_[ids[i]].w - 4) * p.sx; };
            float width = plus ? advance(0) : 0;
            for (unsigned i = begin; i < 3; ++i) width += advance(i);
            float x = p.x - width * p.align;
            const auto draw = [&](unsigned i) {
                const auto r = regions_[ids[i]];
                const float h = r.h * p.sy;
                sprite(r, x, y + p.y - h * .5f, r.w * p.sx, h);
                x += advance(i);
            };
            if (plus) draw(0);
            for (unsigned i = begin; i < 3; ++i) draw(i);
        };

        for (unsigned i = 0; i < count; ++i) {
            const auto& row = rows[i];
            const float y = rowY_[row.rank - 1];
            sprite(regions_[row.driver], portrait_.x - portrait_.w * .5f,
                   y + portrait_.y - portrait_.h * .5f, portrait_.w, portrait_.h);
            caption(columns_[0], y, Rank + row.rank - 1);
            caption(columns_[1], y, Drivers + row.driver);
            points(columns_[2], y, row.racePoints, true);
            points(columns_[3], y, row.cupPoints, false);
            caption(columns_[4], y, row.cupPoints == 1 ? Singular : Plural);
        }

        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, Width, Height, Width, pixels_);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       used, nullptr, vertices);
    }

    // PAL RacedataScenario::UpdatePoints reads the 12-byte row for the
    // entrant count at guest address 0x80890030. This package has at most two.
    static unsigned Points(unsigned count, unsigned rank)
    {
        constexpr unsigned score[2][2]{{15, 0}, {15, 7}};
        return score[count - 1][rank - 1];
    }

private:
    struct Region { uint16_t x, y, w, h; };
    struct Portrait { float x, y, w, h; };
    struct Column { float x, y, sx, sy, align; };
    static constexpr unsigned Width = 512, Height = 256, Drivers = 24, Ranks = 12;
    enum { Rank = 2 * Drivers, Digit = Rank + Ranks, Plus = Digit + 10, Singular, Plural, Regions };

    bool ValidLayout() const
    {
        for (float y : rowY_) if (!std::isfinite(y)) return false;
        if (!std::isfinite(portrait_.x) || !std::isfinite(portrait_.y) ||
            !(portrait_.w > 0 && portrait_.w <= 64 && portrait_.h > 0 && portrait_.h <= 64)) return false;
        for (const auto& c : columns_) {
            if (!std::isfinite(c.x) || !std::isfinite(c.y) ||
                !(c.sx > 0 && c.sx <= 4 && c.sy > 0 && c.sy <= 4 && c.align >= 0 && c.align <= 1)) return false;
        }
        for (const auto& r : regions_)
            if (r.w <= 4 || !r.h || r.x + r.w > Width || r.y + r.h > Height) return false;
        return true;
    }

    uint16_t* pixels_ = nullptr;
    float rowY_[Ranks]{};
    Portrait portrait_{};
    Column columns_[5]{};
    Region regions_[Regions]{};
};
