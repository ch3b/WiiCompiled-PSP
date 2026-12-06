#pragma once

#include "boost-ring-curves.h"
#include "boost-ring-events.h"
#include "item-pickup-resource.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>
#include <array>
#include <cstdio>

namespace BoostEffects {

class RingArt {
public:
    bool Load()
    {
        turboReady_ = Read("mushroom-boost-turbo.psp", turboTextures_);
        if (turboReady_) sceKernelDcacheWritebackRange(turboTextures_.data(), turboTextures_.size());
        childReady_ = Read("mushroom-boost-child.psp", childTextures_);
        if (childReady_) sceKernelDcacheWritebackRange(childTextures_.data(), childTextures_.size());
        ready_ = Read("mushroom-boost-emitters.psp", emitters_) &&
                 Read("mushroom-boost-ring.psp", textures_);
        if (!ready_) return false;
        const unsigned offset = Word(emitters_, 32), length = Word(emitters_, 36);
        ItemPickup::EmitterRecord ring;
        ready_ = offset <= emitters_.size() && length <= emitters_.size() - offset &&
                 ring.Bind(std::span(emitters_).subspan(offset, length)) &&
                 scale_.Bind(ring.ParticleCurve(1), true) && alpha_.Bind(ring.ParticleCurve(4), false) &&
                 events_.Bind(ring.ParticleCurve(2), ring.ParticleCurve(0));
        if (!ready_) return false;
        const auto particle = ring.ParticleParameters();
        width_ = Float(particle, 16);
        height_ = Float(particle, 20);
        uint32_t seed = 0;
        life_ = ring.ParticleLife(seed);
        ready_ = life_ == 8 && width_ == 30.f && height_ == 30.f;
        sceKernelDcacheWritebackRange(textures_.data(), textures_.size());
        return ready_;
    }

    unsigned Draw(unsigned age, ScePspFVector3 center, ScePspFVector3 right, ScePspFVector3 up) const
    {
        if (!ready_ || age >= life_) return 0;
        const auto texture = events_.Texture(age);
        constexpr unsigned SparkBytes = 32 * 32 * 4, RingBytes = 64 * 64 * 4;
        const unsigned side = texture->index == 0 ? 32 : 64;
        const auto* pixels = textures_.data() +
            (side == 32 ? age * SparkBytes : 4 * SparkBytes + (age - 4) * RingBytes);
        const float halfWidth = .005f * width_ * scale_.Sample(age, life_);
        const float halfHeight = .005f * height_ * scale_.Sample(age, life_, 1);
        return DrawQuad(side, pixels, halfWidth, halfHeight, center, right, up);
    }

    unsigned DrawChild(unsigned age, unsigned life, float width, float height, ScePspFVector3 center,
                       ScePspFVector3 right, ScePspFVector3 up) const
    {
        if (!childReady_ || life < 16 || life > 20 || age >= life) return 0;
        const unsigned group = life - 16;
        const unsigned frame = group * (31 + group) / 2 + age;
        return DrawQuad(16, childTextures_.data() + frame * 16 * 16 * 4,
                        .005f * width, .005f * height, center, right, up);
    }

    unsigned DrawTurbo(unsigned age, float width, float height, ScePspFVector3 center,
                       ScePspFVector3 right, ScePspFVector3 up) const
    {
        if (!turboReady_ || age >= 8) return 0;
        return DrawQuad(32, turboTextures_.data() + age * 32 * 32 * 4,
                        .005f * width, .005f * height, center, right, up);
    }

private:
    static unsigned DrawQuad(unsigned side, const uint8_t* pixels, float halfWidth, float halfHeight,
                             ScePspFVector3 center, ScePspFVector3 right, ScePspFVector3 up)
    {
        struct Vertex { float u, v, x, y, z; };
        const auto corner = [&](float x, float y, float u, float v) -> Vertex {
            return {u, v, center.x + x * right.x + y * up.x,
                                center.y + x * right.y + y * up.y,
                                center.z + x * right.z + y * up.z};
        };
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        const auto status = sceGuGetAllStatus();
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthMask(GU_TRUE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_BLEND);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xffffff);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexOffset(0, 0);
        sceGuTexScale(1, 1);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuTexImage(0, side, side, side, pixels);
        auto* quad = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
        quad[0] = corner(-halfWidth, halfHeight, 0, 0);
        quad[1] = corner(-halfWidth, -halfHeight, 0, 1);
        quad[2] = corner(halfWidth, halfHeight, 1, 0);
        quad[3] = corner(halfWidth, -halfHeight, 1, 1);
        sceGumDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                        GU_TRANSFORM_3D, 4, nullptr, quad);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuDepthMask(GU_FALSE);
        sceGuSetAllStatus(status);
        return 2;
    }

    static bool Read(const char* path, std::span<uint8_t> data)
    {
        auto* file = std::fopen(path, "rb");
        if (!file) return false;
        const bool ok = std::fread(data.data(), 1, data.size(), file) == data.size() && std::fgetc(file) == EOF;
        std::fclose(file);
        return ok;
    }
    static uint32_t Word(std::span<const uint8_t> data, unsigned at)
    {
        return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 |
               uint32_t(data[at + 2]) << 16 | uint32_t(data[at + 3]) << 24;
    }

    static float Float(std::span<const uint8_t> data, unsigned at)
    {
        return std::bit_cast<float>(uint32_t(data[at]) << 24 | uint32_t(data[at + 1]) << 16 |
                                    uint32_t(data[at + 2]) << 8 | data[at + 3]);
    }

    std::array<uint8_t, 5520> emitters_{};
    alignas(64) std::array<uint8_t, 81920> textures_{};
    alignas(64) std::array<uint8_t, 90 * 16 * 16 * 4> childTextures_{};
    alignas(64) std::array<uint8_t, 8 * 32 * 32 * 4> turboTextures_{};
    RingCurve scale_, alpha_;
    RingEvents events_;
    float width_{}, height_{};
    unsigned life_{};
    bool ready_{}, childReady_{}, turboReady_{};
};

}
