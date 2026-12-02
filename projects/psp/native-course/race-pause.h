#pragma once

#include "race-log.h"

#include <pspctrl.h>
#include <pspgu.h>
#include <pspkernel.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

class RacePause {
public:
    ~RacePause() { free(pixels_); }

    bool Load()
    {
        auto* file = fopen("pause.ui", "rb");
        if (!file) return false;
        char magic[8];
        constexpr unsigned bytes = Size * Size * sizeof(uint16_t);
        pixels_ = static_cast<uint16_t*>(memalign(64, bytes));
        const bool headerRead = pixels_ && fread(magic, sizeof(magic), 1, file) == 1;
        hasLabels_ = headerRead && std::memcmp(magic, "WCPAUSE2", sizeof(magic)) == 0;
        const unsigned regionCount = hasLabels_ ? RegionCount : LegacyRegionCount;
        const bool ok = headerRead && (hasLabels_ || std::memcmp(magic, "WCPAUSE1", sizeof(magic)) == 0) &&
            fread(&width_, sizeof(width_), 1, file) == 1 && fread(&height_, sizeof(height_), 1, file) == 1 &&
            fread(points_, sizeof(points_), 1, file) == 1 &&
            fread(regions_, sizeof(Region), regionCount, file) == regionCount && fread(pixels_, bytes, 1, file) == 1;
        fclose(file);
        if (!ok || !std::isfinite(width_) || !std::isfinite(height_) ||
            width_ <= 0 || width_ > 480 || height_ <= 0 || height_ > 272) return false;
        for (unsigned i = 0; i < regionCount; ++i) {
            const auto& region = regions_[i];
            if (!region.w || !region.h || region.x + region.w > Size || region.y + region.h > Size)
                return false;
        }
        for (const auto& point : points_) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) return false;
        }
        sceKernelDcacheWritebackRange(pixels_, bytes);
        return true;
    }

    bool Active() const { return active_; }

    bool Update(unsigned pressed, unsigned stage, unsigned raceMs)
    {
        const bool start = pressed & PSP_CTRL_START;
        const bool back = pressed & PSP_CTRL_CIRCLE;
        const bool accept = pressed & PSP_CTRL_CROSS;
        if (!active_) {
            if (start && (stage == 1 || stage == 2)) {
                active_ = true;
                Log("pause-open", raceMs);
            }
            return true;
        }
        const bool cancel = back || start;
        if (confirm_) {
            const bool towardNo = pressed & (PSP_CTRL_LEFT | PSP_CTRL_UP);
            const bool towardYes = pressed & (PSP_CTRL_RIGHT | PSP_CTRL_DOWN);
            // A D-pad edge may change the selection, so let that frame draw
            // before Cross can accept it.
            if (!cancel && (towardNo || towardYes)) {
                if (towardNo != towardYes) yes_ = towardYes;
                return true;
            }
            if (accept && yes_ && !cancel) {
                Log("pause-quit", raceMs);
                return false;
            }
            if (accept || cancel) {
                confirm_ = false;
                Log("pause-quit-cancel", raceMs);
            }
        } else {
            const bool up = pressed & PSP_CTRL_UP;
            const bool down = pressed & PSP_CTRL_DOWN;
            if (!cancel && (up || down)) {
                if (up != down) quit_ = down;
                return true;
            }
            if (accept && quit_ && !cancel) {
                confirm_ = true;
                yes_ = false;
                Log("pause-quit-confirm", raceMs);
            } else if (accept || cancel) {
                active_ = quit_ = false;
                Log("pause-resume", raceMs);
            }
        }
        return true;
    }

    void Draw(bool results = false) const
    {
        struct Vertex { float u, v; uint32_t color; float x, y, z; };
        // Background, two card layers, three legacy text lines, and two two-sprite buttons.
        constexpr unsigned MaxSprites = 10;
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(2 * MaxSprites * sizeof(Vertex)));
        unsigned used = 0;
        constexpr uint32_t White = 0xffffffff;
        constexpr uint32_t Ink = 0xff202020;
        auto sprite = [&](Region r, float x, float y, float w, float h, uint32_t color) {
            vertices[used++] = {float(r.x), float(r.y), color, x, y, 0};
            vertices[used++] = {float(r.x + r.w), float(r.y + r.h), color, x + w, y + h, 0};
        };
        auto solid = [&](float x, float y, float w, float h, uint32_t color) {
            sprite({0, 0, 0, 0}, x, y, w, h, color);
        };
        auto text = [&](unsigned label, Point center, float scale, uint32_t color) {
            const auto& r = regions_[label];
            const float w = r.w * scale, h = r.h * scale;
            sprite(r, center.x - w / 2, center.y - h / 2, w, h, color);
        };
        auto button = [&](Point p, bool focused, unsigned label, float width, float height) {
            const float scale = focused ? 1.0f : .9f;
            width *= scale;
            height *= scale;
            sprite(regions_[focused], p.x - width / 2, p.y - height / 2, width, height,
                   focused ? 0xffb7edff : White);
            text(label, p, 1.2f * scale, Ink);
        };
        auto card = [&](float top, float height) {
            solid(78, top, 324, height, 0xf22d2119);
            solid(78, top, 324, 2, 0xffb7edff);
        };
        solid(0, 0, 480, 272, results ? 0x66000000 : 0x8a000000);
        if (results) {
            card(43, 186);
            if (hasLabels_) {
                text(ResultsTitle, {240, 66}, 1.3f, White);
                text(ResultsHint, {240, 212}, 1.0f, 0xffded4c9);
            }
            solid(105, 151, 270, 1, 0xff605040);
            button({240, 181}, true, Continue, 154, 34);
        } else if (confirm_) {
            card(64, 143);
            if (hasLabels_) {
                text(QuitQuestion, {240, 102}, 1.15f, White);
                text(QuitHint, {240, 189}, 1.0f, 0xffded4c9);
            } else {
                for (unsigned i = 0; i < 3; ++i)
                    text(QuitLine1 + i, {240, 82.0f + 17 * i}, 1.0f, White);
            }
            button({180, 148}, !yes_, No, 104, 36);
            button({300, 148}, yes_, Yes, 104, 36);
        } else {
            if (hasLabels_) {
                text(PauseTitle, {240, points_[0].y - 35}, 1.3f, White);
                text(PauseHint, {240, points_[1].y + 30}, 1.0f, 0xffded4c9);
            }
            const float width = std::min(width_, 324.0f);
            button(points_[0], !quit_, Continue, width, height_);
            button(points_[1], quit_, Quit, width, height_);
        }

        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, Size, Size, Size, pixels_);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       used, nullptr, vertices);
    }

private:
    static void Log(const char* event, unsigned raceMs)
    {
        RaceLog("%s race_ms=%u\n", event, raceMs);
    }

    static constexpr unsigned Size = 256;
    enum {
        Continue = 2, Quit, QuitLine1, No = 7, Yes, LegacyRegionCount,
        PauseTitle = LegacyRegionCount, QuitQuestion, ResultsTitle, PauseHint, QuitHint, ResultsHint,
        RegionCount,
    };
    struct Point { float x, y; };
    struct Region { uint16_t x, y, w, h; };
    float width_ = 0, height_ = 0;
    Point points_[2]{};
    Region regions_[RegionCount]{};
    uint16_t* pixels_ = nullptr;
    bool hasLabels_ = false;
    bool active_ = false, quit_ = false, confirm_ = false, yes_ = false;
};
