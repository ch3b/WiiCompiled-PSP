#pragma once

#include "race-log.h"

#include <pspctrl.h>
#include <pspgu.h>
#include <pspkernel.h>

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <malloc.h>

class RacePause {
public:
    enum class EndAction { None, Next, Quit };
    ~RacePause() { free(pixels_); }

    bool Load()
    {
        auto* file = fopen("pause.ui", "rb");
        if (!file) return false;
        char magic[8];
        const bool headerRead = fread(magic, sizeof(magic), 1, file) == 1;
        nativeText_ = headerRead && std::memcmp(magic, "WCPAUSE5", sizeof(magic)) == 0;
        endMenu_ = nativeText_ || (headerRead && std::memcmp(magic, "WCPAUSE4", sizeof(magic)) == 0);
        authored_ = endMenu_ || (headerRead && std::memcmp(magic, "WCPAUSE3", sizeof(magic)) == 0);
        textureWidth_ = nativeText_ ? 512 : 256;
        const unsigned bytes = textureWidth_ * Height * sizeof(uint16_t);
        pixels_ = static_cast<uint16_t*>(memalign(64, bytes));
        const unsigned regionCount = nativeText_ ? 17 : endMenu_ ? 10 : authored_ ? 7 : 9;
        const bool ok = pixels_ && headerRead && (authored_ || std::memcmp(magic, "WCPAUSE1", sizeof(magic)) == 0) &&
            fread(&width_, sizeof(width_), 1, file) == 1 && fread(&height_, sizeof(height_), 1, file) == 1 &&
            fread(points_, sizeof(points_), 1, file) == 1 &&
            (!authored_ || (fread(quitPoints_, sizeof(quitPoints_), 1, file) == 1 &&
                            fread(&question_, sizeof(question_), 1, file) == 1 &&
                            fread(&captionScale_, sizeof(captionScale_), 1, file) == 1 &&
                            fread(&questionScale_, sizeof(questionScale_), 1, file) == 1 &&
                            fread(&captionColor_, sizeof(captionColor_), 1, file) == 1)) &&
            (!endMenu_ || fread(endPoints_, sizeof(endPoints_), 1, file) == 1) &&
            fread(regions_, sizeof(Region), regionCount, file) == regionCount && fread(pixels_, bytes, 1, file) == 1;
        if (ok && authored_) leaderboardOffset_ = ftell(file);
        fclose(file);
        if (!ok || !std::isfinite(width_) || !std::isfinite(height_) ||
            width_ <= 0 || width_ > 480 || height_ <= 0 || height_ > 272) return false;
        for (unsigned i = 0; i < regionCount; ++i) {
            const auto& region = regions_[i];
            if (!region.w || !region.h || region.x + region.w > textureWidth_ || region.y + region.h > Height)
                return false;
        }
        for (const auto& point : points_) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) return false;
        }
        for (const auto& point : endPoints_) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) return false;
        }
        if (authored_) {
            for (const Point value : {quitPoints_[0], quitPoints_[1], question_, captionScale_, questionScale_})
                if (!std::isfinite(value.x) || !std::isfinite(value.y)) return false;
            for (const Point scale : {captionScale_, questionScale_})
                if (scale.x <= 0 || scale.x > 4 || scale.y <= 0 || scale.y > 4) return false;
        }
        sceKernelDcacheWritebackRange(pixels_, bytes);
        return true;
    }

    bool Active() const { return active_; }
    long LeaderboardOffset() const { return leaderboardOffset_; }

    bool HasEndMenu() const { return endMenu_; }

    EndAction UpdateEnd(unsigned pressed, bool final, bool canAdvance)
    {
        const bool back = pressed & PSP_CTRL_CIRCLE;
        const bool accept = pressed & PSP_CTRL_CROSS;
        const bool up = pressed & PSP_CTRL_UP;
        const bool down = pressed & PSP_CTRL_DOWN;
        if (confirm_) {
            if (back || (accept && !(up || down))) {
                confirm_ = false;
                if (yes_ && !back) return EndAction::Quit;
            } else if (up != down) {
                yes_ = up;
            }
        } else if (up || down) {
            if (!final && up != down) endQuit_ = down;
        } else if (accept && !back) {
            if (!endQuit_ && canAdvance) return EndAction::Next;
            if (endQuit_) {
                confirm_ = true;
                yes_ = false;
            }
        }
        return EndAction::None;
    }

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
            const bool towardNo = pressed & (PSP_CTRL_LEFT | (authored_ ? PSP_CTRL_DOWN : PSP_CTRL_UP));
            const bool towardYes = pressed & (PSP_CTRL_RIGHT | (authored_ ? PSP_CTRL_UP : PSP_CTRL_DOWN));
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

    void Draw(bool results = false, bool dim = true, bool end = false,
              bool final = false, bool canAdvance = true, bool tableOnly = false) const
    {
        struct Vertex { float u, v; uint32_t color; float x, y, z; };
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(16 * sizeof(Vertex)));
        unsigned used = 0;
        auto sprite = [&](Region r, float x, float y, float w, float h, uint32_t color) {
            vertices[used++] = {float(r.x), float(r.y), color, x, y, 0};
            vertices[used++] = {float(r.x + r.w), float(r.y + r.h), color, x + w, y + h, 0};
        };
        auto bar = [&](Point p, bool focused, unsigned label, bool enabled = true) {
            const float scale = focused ? 1.0f : .9f;
            const float w = width_ * scale, h = height_ * scale;
            sprite(regions_[focused], p.x - w / 2, p.y - h / 2, w, h, enabled ? 0xffffffff : 0x80ffffff);
            if (nativeText_ && focused) label += label <= 3 ? 8 : 7;
            const auto& r = regions_[label];
            const float textWidth = r.w * captionScale_.x * scale, textHeight = r.h * captionScale_.y * scale;
            sprite(r, p.x - textWidth / 2, p.y - textHeight / 2, textWidth, textHeight,
                   enabled ? captionColor_ : captionColor_ & 0x80ffffff);
        };
        if (dim) sprite({0, 0, 0, 0}, 0, 0, 480, 272, 0x8a000000);
        if (tableOnly) {
            // The leaderboard uses the same GU overlay state without a button.
        } else if (results) {
            bar({240, 194}, true, 2);
        } else if (confirm_ && authored_) {
            const auto& r = regions_[4];
            const float w = r.w * questionScale_.x, h = r.h * questionScale_.y;
            sprite(r, question_.x - w / 2, question_.y - h / 2, w, h, 0xffffffff);
            bar(quitPoints_[0], !yes_, 5);
            bar(quitPoints_[1], yes_, 6);
        } else if (confirm_) {
            for (unsigned i = 0; i < 3; ++i) {
                const auto& r = regions_[4 + i];
                sprite(r, 240 - r.w * .6f, 75 + 23 * i, r.w * 1.2f, r.h * 1.2f, 0xffffffff);
            }
            // Confirmation buttons share the source panel with the two menu rows.
            for (unsigned i = 0; i < 2; ++i) {
                const float x = i ? 300.0f : 180.0f;
                const bool selected = yes_ == bool(i);
                sprite(regions_[selected], x - 50, 163, 100, 35, 0xffffffff);
                const auto& r = regions_[7 + i];
                sprite(r, x - r.w * .6f, 171, r.w * 1.2f, r.h * 1.2f, captionColor_);
            }
        } else if (end && endMenu_) {
            const auto* points = endPoints_ + (final ? 3 : 0);
            bar(points[0], !endQuit_, final ? 9 : 7, canAdvance);
            // Replay playback has no native binding.
            bar(points[1], false, 8, false);
            if (!final) bar(points[2], endQuit_, 3);
        } else {
            bar(points_[0], !quit_, 2);
            bar(points_[1], quit_, 3);
        }

        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, textureWidth_, Height, textureWidth_, pixels_);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        const auto filter = nativeText_ ? GU_LINEAR : GU_NEAREST;
        sceGuTexFilter(filter, filter);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        if (used) sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       used, nullptr, vertices);
    }

private:
    static void Log(const char* event, unsigned raceMs)
    {
        RaceLog("%s race_ms=%u\n", event, raceMs);
    }

    static constexpr unsigned Height = 256;
    unsigned textureWidth_ = 256;
    struct Point { float x, y; };
    struct Region { uint16_t x, y, w, h; };
    float width_ = 0, height_ = 0;
    Point points_[2]{};
    Point quitPoints_[2]{}, question_{}, endPoints_[5]{};
    Point captionScale_{1.2f, 1.2f}, questionScale_{};
    Region regions_[17]{};
    uint32_t captionColor_ = 0xff202020;
    uint16_t* pixels_ = nullptr;
    long leaderboardOffset_ = 0;
    bool authored_ = false, endMenu_ = false, endQuit_ = false, nativeText_ = false;
    bool active_ = false, quit_ = false, confirm_ = false, yes_ = false;
};
