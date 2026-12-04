#pragma once

#include "item-pickup-playback.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <memory>
#include <vector>

namespace ItemPickup {

class PickupVisual {
public:
    bool Load()
    {
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen("pickup-textures.psp", "rb"), &std::fclose);
        Header header{};
        if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
            std::memcmp(header.magic, "WCPICKTX", 8) || header.size != maps_.size() ||
            header.count != images_.size() ||
            std::fread(images_.data(), sizeof(Image), images_.size(), file.get()) != images_.size() ||
            std::fseek(file.get(), 0, SEEK_SET) != 0 ||
            std::fread(maps_.data(), maps_.size(), 1, file.get()) != 1)
            return false;
        constexpr std::array<unsigned, 3> widths{8, 32, 64}, heights{16, 32, 64};
        for (unsigned i = 0; i < images_.size(); ++i) {
            const auto& image = images_[i];
            const auto bytes = widths[i] * heights[i] * 4;
            if (image.width != widths[i] || image.height != heights[i] ||
                image.offset % 16 || image.offset > header.size || bytes > header.size - image.offset)
                return false;
        }
        return true;
    }

    template<class Visible>
    unsigned Draw(const PickupPlayback& effect, ScePspFVector3 right, ScePspFVector3 up, Visible visible)
    {
        unsigned draws = 0, used = 0;
        for (auto& texture : materialTextures_) texture.used = false;
        effect.ForEachActive([&](EmitterKind kind, Vec3 point, Vec3, const ParticleVisual& particle) {
            const float halfWidth = particle.size[0] * particle.scale[0] * .005f;
            const float halfHeight = particle.size[1] * particle.scale[1] * .005f;
            if (!visible(point, std::sqrt(halfWidth * halfWidth + halfHeight * halfHeight))) return;
            const auto& material = effect.Material(kind);
            const auto* texture = Bake(material, kind, particle.colors);
            if (!texture) return;
            if (!used++) Begin();
            const auto* dimensions = kind == EmitterKind::Chips ? &images_[1] : &images_[2];
            const auto destination = material.blend.destination == 1 ? GU_FIX : GU_ONE_MINUS_SRC_ALPHA;
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, destination, 0, 0xffffffffu);
            sceGuTexImage(0, dimensions->width, dimensions->height, dimensions->width, texture);
            auto* quad = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
            quad[0] = BillboardCorner(point, right, up, -halfWidth, halfHeight, 0.f, 0.f);
            quad[1] = BillboardCorner(point, right, up, -halfWidth, -halfHeight, 0.f, 1.f);
            quad[2] = BillboardCorner(point, right, up, halfWidth, halfHeight, 1.f, 0.f);
            quad[3] = BillboardCorner(point, right, up, halfWidth, -halfHeight, 1.f, 1.f);
            sceGumDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                            GU_TRANSFORM_3D, 4, nullptr, quad);
            ++draws;
        });
        if (used) {
            sceGuDisable(GU_BLEND);
            sceGuDepthMask(GU_FALSE);
        }
        return draws * 2;
    }

private:
    using Rgba = ParticleMaterial::Rgba;
    using Buffer = std::unique_ptr<uint8_t, decltype(&std::free)>;
    struct Header { char magic[8]; uint32_t size, count; };
    struct Image { uint32_t width, height, offset; };
    struct Vertex { float u, v, x, y, z; };
    struct MaterialTexture {
        uint32_t key = 0;
        unsigned size = 0;
        bool used = false;
        Buffer pixels{nullptr, &std::free};
    };

    static Vertex BillboardCorner(Vec3 point, ScePspFVector3 right, ScePspFVector3 up,
                                  float x, float y, float u, float v)
    {
        return {u, v, point.x * .01f + x * right.x + y * up.x,
                      point.y * .01f + x * right.y + y * up.y,
                      point.z * .01f + x * right.z + y * up.z};
    }

    static void Begin()
    {
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_BLEND);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexOffset(0, 0);
        sceGuTexScale(1, 1);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    }

    Rgba Sample(const Image& image, float u, float v) const
    {
        const float x = std::clamp(u * image.width - .5f, 0.f, float(image.width - 1));
        const float y = std::clamp(v * image.height - .5f, 0.f, float(image.height - 1));
        const unsigned x0 = unsigned(x), y0 = unsigned(y);
        const unsigned x1 = std::min<unsigned>(x0 + 1, image.width - 1), y1 = std::min<unsigned>(y0 + 1, image.height - 1);
        const auto pixel = [&](unsigned sx, unsigned sy) { return maps_.data() + image.offset + (sy * image.width + sx) * 4; };
        const auto* a = pixel(x0, y0);
        const auto* b = pixel(x1, y0);
        const auto* c = pixel(x0, y1);
        const auto* d = pixel(x1, y1);
        Rgba sample{};
        for (unsigned i = 0; i < sample.size(); ++i) {
            const float upper = std::lerp(float(a[i]), float(b[i]), x - x0);
            const float lower = std::lerp(float(c[i]), float(d[i]), x - x0);
            sample[i] = uint8_t(std::lerp(upper, lower, y - y0) + .5f);
        }
        return sample;
    }

    const uint8_t* Bake(const ParticleMaterial& material, EmitterKind kind, const std::array<uint8_t, 16>& colors)
    {
        const bool chips = kind == EmitterKind::Chips;
        const uint32_t key = 1u | unsigned(chips) << 1 | uint32_t(colors[3]) << 8 |
            (chips ? 0 : uint32_t(colors[7]) << 16 | uint32_t(colors[15]) << 24);
        auto slot = std::find_if(materialTextures_.begin(), materialTextures_.end(),
                                 [&](const MaterialTexture& t) { return t.key == key; });
        if (slot != materialTextures_.end()) {
            slot->used = true;
            return slot->pixels.get();
        }
        const auto& first = images_[chips ? 0 : 1];
        const auto& second = images_[chips ? 1 : 2];
        const unsigned size = second.width * second.height * 4;
        slot = std::find_if(materialTextures_.begin(), materialTextures_.end(),
                            [&](const MaterialTexture& t) { return !t.used && t.size == size; });
        if (slot == materialTextures_.end()) {
            Buffer pixels(static_cast<uint8_t*>(memalign(64, size)), &std::free);
            if (!pixels) return nullptr;
            materialTextures_.push_back({0, size, false, std::move(pixels)});
            slot = std::prev(materialTextures_.end());
        }
        auto* target = slot->pixels.get();
        // The source shard's map-zero scale is 0.52 in both axes about its center.
        const float scale = chips ? 1.f : .52f;
        for (unsigned y = 0; y < second.height; ++y) {
            for (unsigned x = 0; x < second.width; ++x) {
                const float u = (float(x) + .5f) / second.width;
                const float v = (float(y) + .5f) / second.height;
                Rgba tex1{};
                std::memcpy(tex1.data(), maps_.data() + second.offset + (y * second.width + x) * 4, 4);
                const Rgba tex0 = Sample(first, .5f + (u - .5f) * scale, .5f + (v - .5f) * scale);
                const auto rgba = material.Shade({tex0, tex1}, colors);
                std::memcpy(target + (y * second.width + x) * 4, rgba.data(), 4);
            }
        }
        sceKernelDcacheWritebackRange(target, size);
        slot->key = key;
        slot->used = true;
        return target;
    }

    std::array<uint8_t, 21056> maps_{};
    std::array<Image, 3> images_{};
    std::vector<MaterialTexture> materialTextures_;
};

}
