#pragma once

#include "blooper-ink-data.h"

#include <pspgu.h>
#include <pspkernel.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <memory>

namespace BlooperInk {

class Visual {
public:
    bool Load(const char* path)
    {
        if (!bank_.Load(path, 0)) return false;
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File sine(std::fopen("item-sine.bin", "rb"), &std::fclose);
        if (!sine || std::fread(sineTable_.data(), sineTable_.size(), 1, sine.get()) != 1 ||
            std::fgetc(sine.get()) != EOF) return false;
        File file(std::fopen(path, "rb"), &std::fclose);
        constexpr unsigned TextureTable = 20 + Bank::RacerCount * Bank::EmitterCount * 8;
        if (!file || std::fseek(file.get(), TextureTable, SEEK_SET) ||
            std::fread(textures_.data(), sizeof(Texture), textures_.size(), file.get()) != textures_.size())
            return false;
        // The ordinary ink pass references gessoSumi2I4. The deeper
        // splats select gessoSumi0 or gessoSumi1 on the texture curve.
        for (unsigned k : {0u, 3u, 4u}) {
            const auto& tex = textures_[k];
            const unsigned side = k == 0 ? 128 : 64;
            const unsigned size = side * side * 4;
            if (tex.width != side || tex.height != side || std::fseek(file.get(), long(tex.offset), SEEK_SET))
                return false;
            auto& pixels = images_[k];
            pixels.reset(static_cast<uint8_t*>(memalign(64, size)));
            if (!pixels || std::fread(pixels.get(), size, 1, file.get()) != 1) return false;
            sceKernelDcacheWritebackRange(pixels.get(), size);
        }
        return true;
    }

    void Start(unsigned splats, const std::array<uint16_t, 5>& seeds)
    {
        age_ = 0;
        for (unsigned layer = 0; layer < deep_.size(); ++layer) {
            auto& particles = deep_[layer];
            particles.count = 0;
            if (layer >= splats) continue;
            const unsigned emitter = layer + 2;
            const auto emission = bank_.EmitterEmission(emitter);
            uint32_t seed = emission.authoredSeed ? emission.authoredSeed : seeds[emitter];
            particles.count = std::min<unsigned>(emission.count, particles.births.size());
            particles.field = bank_.DeepSplatField(emitter);
            for (unsigned i = 0; i < particles.count; ++i)
                particles.births[i] = bank_.NextDiscParticle(emitter, seed, sineTable_);
        }
    }

    unsigned Draw(unsigned splats, unsigned age, float focal, unsigned width, unsigned height)
    {
        if (age >= Bank::Lifetime || !splats) return 0;
        while (age_ < age) {
            ++age_;
            for (auto& layer : deep_)
                for (unsigned i = 0; i < layer.count; ++i)
                    if (age_ < layer.births[i].lifetime)
                        Bank::StepDiscParticle(layer.births[i], layer.field);
        }
        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_BLEND);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        unsigned drawn = DrawLayer(0, 0, age, 0, focal, width, height);
        if (splats >= 2) drawn += DrawLayer(1, 0, age, 0, focal, width, height);
        constexpr unsigned inkColor = 0x005f5751u;
        for (unsigned i = 0; i < deep_.size(); ++i) {
            const auto& particles = deep_[i];
            for (unsigned j = 0; j < particles.count; ++j) {
                const auto& birth = particles.births[j];
                if (age < birth.lifetime) {
                    // The authored deep emitters rotate their local XZ plane by +90° about X.
                    const ItemPickup::Vec3 screenOffset{birth.position.x, -birth.position.z, birth.position.y};
                    drawn += DrawLayer(i + 2, birth.texture, age, inkColor, focal, width, height,
                                       screenOffset, birth.scale, birth.lifetime);
                }
            }
        }
        sceGuDisable(GU_BLEND);
        return drawn;
    }

private:
    struct Free { void operator()(uint8_t* p) const { std::free(p); } };
    using Pixels = std::unique_ptr<uint8_t, Free>;
    struct Texture { uint32_t width, height, offset; };
    struct Vertex { float u, v; uint32_t color; float x, y, z; };

    unsigned DrawLayer(unsigned emitter, unsigned image, unsigned age, unsigned rgb,
                       float focal, unsigned width, unsigned height, ItemPickup::Vec3 offset = {},
                       float birthScale = 1.f, unsigned lifetime = Bank::Lifetime) const
    {
        const auto frame = bank_.Sample(emitter, age, lifetime);
        const float cameraZ = frame.origin[2] + offset.z;
        if (!frame.alpha || !images_[image] || cameraZ >= 0) return 0;
        const float pixelScale = focal / -cameraZ;
        const float centerX = float(width) * .5f + (frame.origin[0] + offset.x) * pixelScale;
        const float centerY = float(height) * .5f - (frame.origin[1] + offset.y) * pixelScale;
        const float x = frame.size[0] * frame.scale[0] * birthScale * .5f * pixelScale;
        const float y = frame.size[1] * frame.scale[1] * birthScale * .5f * pixelScale;
        const float u = frame.primaryTextureScale[0] * .5f;
        const float v = frame.primaryTextureScale[1] * .5f;
        const auto color = rgb | uint32_t(frame.alpha) << 24;
        const auto& tex = textures_[image];
        sceGuTexImage(0, tex.width, tex.height, tex.width, images_[image].get());
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(2 * sizeof(Vertex)));
        vertices[0] = {.5f - u, .5f - v, color, centerX - x, centerY - y, 0};
        vertices[1] = {.5f + u, .5f + v, color, centerX + x, centerY + y, 0};
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                       GU_TRANSFORM_2D, 2, nullptr, vertices);
        return 1;
    }

    struct Particles {
        std::array<Bank::DiscParticle, 10> births{};
        unsigned count = 0;
        Bank::RadialField field{};
    };
    Bank bank_;
    unsigned age_ = 0;
    std::array<Particles, 3> deep_{};
    std::array<uint8_t, ItemPickup::EmitterBank::SineTableBytes> sineTable_{};
    std::array<Texture, 5> textures_{};
    std::array<Pixels, 5> images_{};
};

}
