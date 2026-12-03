#pragma once

#include "race-gp-points.h"

#include <pspgu.h>
#include <pspkernel.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

class RaceLeaderboard {
public:
    enum class Page { Legacy, Race, Cup };
    static constexpr unsigned ExitFrames = 11;
    struct Row {
        unsigned driver, rank, racePoints, cupPoints;
        bool local;
        unsigned finishMs = 0;
    };

    ~RaceLeaderboard() { if (owned_) free(pixels_); }
    static constexpr unsigned AtlasBytes() { return Width * Height * sizeof(uint16_t); }
    bool SupportsSequence() const { return sequence_; }
    bool Available() const { return pixels_ != nullptr; }

    bool Load(long offset, void* storage = nullptr)
    {
        if (offset <= 0) return false;
        auto* file = fopen("pause.ui", "rb");
        if (!file) return false;
        char magic[8];
        const bool magicRead = fseek(file, offset, SEEK_SET) == 0 && fread(magic, sizeof(magic), 1, file) == 1;
        palette_ = magicRead && std::memcmp(magic, "WCGPRSL5", sizeof(magic)) == 0;
        sequence_ = palette_ || (magicRead &&
            (std::memcmp(magic, "WCGPRSL3", sizeof(magic)) == 0 ||
             std::memcmp(magic, "WCGPRSL4", sizeof(magic)) == 0));
        animated_ = sequence_ || (magicRead && std::memcmp(magic, "WCGPRSL2", sizeof(magic)) == 0);
        const unsigned regionCount = palette_ ? unsigned(Regions) : sequence_ ? unsigned(LocalTimeGlyphs)
            : animated_ ? unsigned(TimeGlyphs) : unsigned(Unselected);
        const bool header = magicRead && (animated_ || std::memcmp(magic, "WCGPRSL1", sizeof(magic)) == 0) &&
            fread(rowY_, sizeof(rowY_), 1, file) == 1 &&
            (!animated_ || fread(delays_, sizeof(delays_), 1, file) == 1) &&
            fread(&portrait_, sizeof(portrait_), 1, file) == 1 &&
            (!animated_ || fread(rowShape_, sizeof(rowShape_), 1, file) == 1) &&
            fread(columns_, sizeof(Column), sequence_ ? 6 : 5, file) == (sequence_ ? 6u : 5u) &&
            (!animated_ || fread(intro_, sizeof(intro_), 1, file) == 1) &&
            (!sequence_ || fread(exitX_, sizeof(exitX_), 1, file) == 1) &&
            fread(regions_, sizeof(Region), regionCount, file) == regionCount;
        if (!header || !ValidLayout(regionCount)) {
            fclose(file);
            return false;
        }
        constexpr unsigned bytes = AtlasBytes();
        auto* pixels = static_cast<uint16_t*>(storage ? storage : memalign(64, bytes));
        const bool read = pixels && fread(pixels, bytes, 1, file) == 1;
        fclose(file);
        if (!read) {
            if (!storage) free(pixels);
            return false;
        }
        sceKernelDcacheWritebackRange(pixels, bytes);
        pixels_ = pixels;
        owned_ = !storage;
        return true;
    }

    bool CanAdvance(const Row* rows, unsigned count, Page page, unsigned frames) const
    {
        for (unsigned i = 0; i < count; ++i) {
            const unsigned pointFrames = page == Page::Race ? rows[i].racePoints * FramesPerPoint : 0;
            if (frames < std::max(EntranceFrames(count), pointFrames + ExitFrames)) return false;
        }
        return true;
    }

    void Draw(const Row* rows, unsigned count, unsigned frames, Page page = Page::Legacy,
              unsigned exitFrame = 0) const
    {
        struct Vertex { float u, v; uint32_t color; float x, y, z; };
        // Row material, portrait, name, rank, the two point values, and pts.
        constexpr unsigned SpritesPerRow = 18;
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(2 * count * SpritesPerRow * sizeof(Vertex)));
        unsigned used = 0;
        float slide = 0;
        unsigned alpha = 255;
        const auto sprite = [&](Region r, float x, float y, float w, float h) {
            if (!alpha) return;
            x += slide;
            const uint32_t color = 0xffffff | uint32_t(alpha) << 24;
            vertices[used++] = {float(r.x), float(r.y), color, x, y, 0};
            vertices[used++] = {float(r.x + r.w), float(r.y + r.h), color, x + w, y + h, 0};
        };
        const auto caption = [&](const Column& p, float y, unsigned id) {
            const auto r = regions_[id];
            const float w = r.w * p.sx, h = r.h * p.sy;
            sprite(r, p.x - w * p.align, y + p.y - h * .5f, w, h);
        };
        const auto glyphs = [&](const Column& p, float y, const unsigned* ids, unsigned count) {
            const auto advance = [&](unsigned id) { return (regions_[id].w - 4) * p.sx; };
            float width = 0;
            for (unsigned i = 0; i < count; ++i) width += advance(ids[i]);
            float x = p.x - width * p.align;
            for (unsigned i = 0; i < count; ++i) {
                const auto r = regions_[ids[i]];
                const float h = r.h * p.sy;
                sprite(r, x, y + p.y - h * .5f, r.w * p.sx, h);
                x += advance(ids[i]);
            }
        };
        const auto points = [&](const Column& p, float y, unsigned value, bool plus, bool local) {
            const unsigned base = !palette_ || local ? unsigned(Digit)
                : plus ? unsigned(RivalEarnedGlyphs) : unsigned(RivalTotalGlyphs);
            const unsigned ids[]{base + value / 100, base + value / 10 % 10, base + value % 10};
            const unsigned begin = value >= 100 ? 0 : value >= 10 ? 1 : 2;
            unsigned number[4];
            unsigned used = 0;
            if (plus) number[used++] = base + 10;
            for (unsigned i = begin; i < 3; ++i) number[used++] = ids[i];
            glyphs(p, y, number, used);
        };
        const auto time = [&](float y, unsigned ms, bool local) {
            if (!ms) return;
            ms = std::min(ms, 5999999u);
            const unsigned digits[]{ms / 600000, ms / 60000 % 10, 10, ms / 10000 % 6,
                                    ms / 1000 % 10, 11, ms / 100 % 10, ms / 10 % 10, ms % 10};
            unsigned ids[9];
            for (unsigned i = 0; i < 9; ++i) ids[i] = (palette_ && local ? LocalTimeGlyphs : TimeGlyphs) + digits[i];
            glyphs(columns_[5], y, ids, 9);
        };

        for (unsigned i = 0; i < count; ++i) {
            const auto& row = rows[i];
            const unsigned index = row.rank - 1;
            const float y = rowY_[index];
            constexpr Frame stationary{0, {255, 255, 255, 255, 255, 255, 255}};
            const unsigned frameIndex = frames >= delays_[index] ? frames - delays_[index] : 0;
            const auto& frame = animated_ ? intro_[std::min(frameIndex, IntroFrames - 1)] : stationary;
            slide = exitFrame && sequence_ ? exitX_[std::min(exitFrame, ExitFrames - 1)] : frame.x;
            if (animated_) {
                alpha = 255;
                sprite(regions_[row.local ? Selected : Unselected], 240 - rowShape_[0] * .5f,
                       y - rowShape_[1] * .5f, rowShape_[0], rowShape_[1]);
            }
            alpha = frame.alpha[0];
            sprite(regions_[row.driver], portrait_.x - portrait_.w * .5f,
                   y + portrait_.y - portrait_.h * .5f, portrait_.w, portrait_.h);
            alpha = frame.alpha[1];
            caption(columns_[0], y, Rank + row.rank - 1);
            if (page == Page::Race) {
                alpha = sequence_ ? frame.alpha[6] : frame.alpha[2];
                if (sequence_) time(y, row.finishMs, row.local);
            } else {
                alpha = frame.alpha[2];
                caption(columns_[1], y, (animated_ && row.local ? unsigned(LocalDrivers) : Drivers) + row.driver);
            }
            if (page != Page::Cup) {
                alpha = frame.alpha[3];
                points(columns_[2], y, row.racePoints, true, row.local);
            }
            const unsigned total = page == Page::Race
                ? row.cupPoints - row.racePoints + std::min(row.racePoints, frames / FramesPerPoint)
                : row.cupPoints;
            alpha = frame.alpha[4];
            points(columns_[3], y, total, false, row.local);
            alpha = frame.alpha[5];
            caption(columns_[4], y, (palette_ && !row.local ? RivalUnit : Singular) + (total != 1));
        }

        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, Width, Height, Width, pixels_);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       used, nullptr, vertices);
    }

    static unsigned Points(unsigned count, unsigned rank)
    {
        return GrandPrixPoints(count, rank);
    }

private:
    struct Region { uint16_t x, y, w, h; };
    struct Portrait { float x, y, w, h; };
    struct Column { float x, y, sx, sy, align; };
    struct Frame { float x; uint8_t alpha[7]; };
    static_assert(sizeof(Frame) == 12);
    static constexpr unsigned Width = 512, Height = 256, Drivers = 24, Ranks = 12, IntroFrames = 71;
    enum { Rank = 2 * Drivers, Digit = Rank + Ranks, Plus = Digit + 10, Singular, Plural,
           Unselected, Selected, LocalDrivers, TimeGlyphs = LocalDrivers + Drivers,
           LocalTimeGlyphs = TimeGlyphs + 12, RivalEarnedGlyphs = LocalTimeGlyphs + 12,
           RivalTotalGlyphs = RivalEarnedGlyphs + 11, RivalUnit = RivalTotalGlyphs + 10, Regions = RivalUnit + 2 };
    // CtrlRaceResult stores tenths of a point and transfers two per update.
    static constexpr unsigned FramesPerPoint = 5;
    unsigned EntranceFrames(unsigned count) const
    {
        return IntroFrames + *std::max_element(delays_, delays_ + count);
    }

    bool ValidLayout(unsigned regionCount) const
    {
        for (float y : rowY_) if (!std::isfinite(y)) return false;
        if (!std::isfinite(portrait_.x) || !std::isfinite(portrait_.y) ||
            !(portrait_.w > 0 && portrait_.w <= 64 && portrait_.h > 0 && portrait_.h <= 64)) return false;
        for (unsigned i = 0; i < (sequence_ ? 6u : 5u); ++i) {
            const auto& c = columns_[i];
            if (!std::isfinite(c.x) || !std::isfinite(c.y) ||
                !(c.sx > 0 && c.sx <= 4 && c.sy > 0 && c.sy <= 4 && c.align >= 0 && c.align <= 1)) return false;
        }
        for (unsigned i = 0; i < regionCount; ++i) {
            const auto& r = regions_[i];
            if (r.w <= 4 || !r.h || r.x + r.w > Width || r.y + r.h > Height) return false;
        }
        if (animated_) {
            if (!(rowShape_[0] > 0 && rowShape_[0] <= 480 && rowShape_[1] > 0 && rowShape_[1] <= 272))
                return false;
            for (const auto& frame : intro_) if (!std::isfinite(frame.x)) return false;
        }
        if (sequence_) for (float x : exitX_) if (!std::isfinite(x)) return false;
        return true;
    }

    uint16_t* pixels_ = nullptr;
    bool owned_ = false;
    bool animated_ = false, sequence_ = false, palette_ = false;
    float rowY_[Ranks]{};
    uint8_t delays_[Ranks]{};
    Portrait portrait_{};
    float rowShape_[2]{};
    Column columns_[6]{};
    Frame intro_[IntroFrames]{};
    float exitX_[ExitFrames]{};
    Region regions_[Regions]{};
};
