#pragma once

#include "item-lightning-playback.h"
#include "item-lightning-bolt.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <cstdlib>
#include <malloc.h>
#include <memory>

namespace ItemPickup {

class LightningElectricVisual {
public:
    unsigned Draw(const LightningElectricPlayback& effect, const LightningBank& bank,
                  ScePspFVector3 right, ScePspFVector3 up)
    {
        unsigned drawn = 0;
        effect.ForEachParticle([&](Vec3 position, const auto& pose, unsigned, Vec3 scale) {
            const auto map = bank.Texture(pose.texture.texture);
            const auto* pixels = Texture(effect.Style(), map, pose);
            if (!pixels) return;
            if (drawn++ == 0) {
                Begin();
                sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
            }
            sceGuColor(0x00ffffffu | unsigned(pose.color[3]) << 24);
            sceGuTexImage(0, map.width, map.height, map.width, pixels);
            const float halfX = pose.size[0] * scale.x * .005f;
            const float halfY = pose.size[1] * scale.y * .005f;
            const float left = pose.texture.flip & 1 ? 1.f : 0.f;
            const float top = pose.texture.flip & 2 ? 1.f : 0.f;
            const auto corner = [&](float x, float y, float u, float v) -> Vertex {
                return {u, v, position.x * .01f + right.x*x + up.x*y,
                        position.y * .01f + right.y*x + up.y*y,
                        position.z * .01f + right.z*x + up.z*y};
            };
            auto* quad = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
            quad[0] = corner(-halfX, halfY, left, top);
            quad[1] = corner(-halfX, -halfY, left, 1.f-top);
            quad[2] = corner(halfX, halfY, 1.f-left, top);
            quad[3] = corner(halfX, -halfY, 1.f-left, 1.f-top);
            sceGumDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                           GU_TRANSFORM_3D, 4, nullptr, quad);
        });
        if (drawn) {
            sceGuColor(0xffffffffu);
            sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
            sceGuDisable(GU_BLEND);
            sceGuDepthMask(GU_FALSE);
        }
        return drawn * 2;
    }

    unsigned DrawBolts(const LightningBoltPlayback& effect, const LightningBank& bank,
                       ScePspFVector3 right, ScePspFVector3 up)
    {
        unsigned drawn = 0;
        const float length = std::hypot(right.x, right.z);
        if (length <= 0.f) return 0;
        const float x = right.x / length, z = right.z / length;
        effect.ForEachParticle([&](const auto& particle) {
            if (!drawn) {
                if (!boltPixels_) {
                    const auto map = bank.Texture("rk_thunder1");
                    if (map.width != 32 || map.height != 64) return;
                    boltPixels_.reset(static_cast<uint8_t*>(memalign(64, map.pixels.size())));
                    if (!boltPixels_) return;
                    for (unsigned i = 0; i < map.pixels.size(); i += 4) {
                        const auto& p = map.pixels;
                        const auto rgba = effect.Line().Shade({p[i], p[i+1], p[i+2], p[i+3]});
                        std::copy(rgba.begin(), rgba.end(), boltPixels_.get() + i);
                    }
                    sceKernelDcacheWritebackRange(boltPixels_.get(), map.pixels.size());
                }
                Begin();
                sceGuTexImage(0, 32, 64, 32, boltPixels_.get());
            }
            DrawYBillboard(particle.position, particle.width, particle.height, x, z);
            ++drawn;
        });
        effect.ForEachSpark([&](Vec3 position, const auto& pose, unsigned age) {
            if (age >= sparks_.size()) return;
            const auto map = bank.Texture("rk_ring1_");
            if (map.width != Side || map.height != Side) return;
            auto& pixels = sparks_[age];
            if (!pixels) {
                pixels.reset(static_cast<uint8_t*>(memalign(64, map.pixels.size())));
                if (!pixels) return;
                for (unsigned i = 0; i < map.pixels.size(); i += 4) {
                    const auto& p = map.pixels;
                    const auto rgba = effect.Spark().Shade({p[i], p[i+1], p[i+2], p[i+3]}, pose.color[3]);
                    std::copy(rgba.begin(), rgba.end(), pixels.get() + i);
                }
                sceKernelDcacheWritebackRange(pixels.get(), map.pixels.size());
            }
            if (!drawn) Begin();
            sceGuTexImage(0, Side, Side, Side, pixels.get());
            DrawYBillboard(position, pose.size[0] * pose.scale[0], pose.size[1] * pose.scale[1], x, z);
            ++drawn;
        });
        const auto drawFlat = [&](Vec3 point, float width, float height, unsigned alpha,
                                  const auto& texture, const auto& style) {
            const auto map = bank.Texture(texture.texture);
            if (map.pixels.empty()) return;
            auto slot = std::find_if(small_.begin(), small_.end(), [&](const auto& entry) {
                return entry.name == texture.texture && entry.alpha == alpha;
            });
            if (slot == small_.end()) {
                slot = std::find_if(small_.begin(), small_.end(), [](const auto& entry) { return !entry.pixels; });
                if (slot == small_.end()) return;
                slot->pixels.reset(static_cast<uint8_t*>(memalign(64, map.pixels.size())));
                if (!slot->pixels) return;
                slot->name = texture.texture;
                slot->alpha = alpha;
                for (unsigned i=0; i<map.pixels.size(); i+=4) {
                    const auto& p = map.pixels;
                    const std::array rgba{p[i],p[i+1],p[i+2],p[i+3]};
                    const auto cooked = style.Shade(rgba,alpha);
                    std::copy(cooked.begin(), cooked.end(), slot->pixels.get() + i);
                }
                sceKernelDcacheWritebackRange(slot->pixels.get(), map.pixels.size());
            }
            if (!drawn) Begin();
            sceGuTexImage(0, map.width, map.height, map.width, slot->pixels.get());
            const float w = width*.005f, h = height*.005f;
            const float u = texture.flip & 1 ? 1.f : 0.f, v = texture.flip & 2 ? 1.f : 0.f;
            const auto corner = [&](float sx,float sy,float s,float t) -> Vertex {
                return {s,t,point.x*.01f + right.x*sx + up.x*sy,point.y*.01f + right.y*sx + up.y*sy,
                            point.z*.01f + right.z*sx + up.z*sy};
            };
            auto* quad = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
            quad[0]=corner(-w,h,u,v);
            quad[1]=corner(-w,-h,u,1.f-v);
            quad[2]=corner(w,h,1.f-u,v);
            quad[3]=corner(w,-h,1.f-u,1.f-v);
            sceGumDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                           GU_TRANSFORM_3D, 4, nullptr, quad);
            ++drawn;
        };
        effect.ForEachSmall([&](Vec3 point, float width, float height, unsigned alpha,
                                const auto& texture, bool bolt) {
            if (bolt) drawFlat(point,width,height,alpha,texture,effect.SmallBolt());
            else drawFlat(point,width,height,alpha,texture,effect.SmallSpark());
        });
        effect.ForEachUpward([&](Vec3 point, const auto& pose, unsigned) {
            drawFlat(point, pose.size[0]*pose.scale[0], pose.size[1]*pose.scale[1], pose.color[3],
                     LightningTextureCurve::Choice{"sparkTex3",0,0}, effect.UpwardSpark());
        });
        effect.ForEachChip([&](Vec3 point,const auto& size) {
            drawFlat(point,size[0],size[1],effect.Chip().Alpha(),
                     LightningTextureCurve::Choice{"rk_firechip",0,0},effect.Chip());
        });
        if (drawn) {
            sceGuDisable(GU_BLEND);
            sceGuDepthMask(GU_FALSE);
        }
        return drawn * 2;
    }

private:
    static constexpr unsigned Side = 64;
    struct Vertex { float u, v, x, y, z; };
    struct Free { void operator()(uint8_t* pixels) const { std::free(pixels); } };
    std::array<std::unique_ptr<uint8_t, Free>, 2> sparks_;
    std::unique_ptr<uint8_t, Free> boltPixels_;
    struct SmallTexture {
        std::string_view name;
        unsigned alpha = 0;
        std::unique_ptr<uint8_t, Free> pixels;
    };
    // Four original bolt texture choices across four alpha frames, plus
    // the single-frame ground ring, four upward-spark alpha frames, and chips.
    std::array<SmallTexture, 22> small_;
    // Texture curves can choose separate maps with different dimensions.
    std::array<SmallTexture, 6> electricTextures_;

    static void DrawYBillboard(Vec3 position, float width, float height, float x, float z)
    {
        const float halfX = width * .005f, halfY = height * .005f;
        const float centerX = position.x * .01f, centerY = position.y * .01f, centerZ = position.z * .01f;
        auto* quad = static_cast<Vertex*>(sceGuGetMemory(4 * sizeof(Vertex)));
        quad[0] = {0, 0, centerX - x*halfX, centerY + halfY, centerZ - z*halfX};
        quad[1] = {0, 1, centerX - x*halfX, centerY - halfY, centerZ - z*halfX};
        quad[2] = {1, 0, centerX + x*halfX, centerY + halfY, centerZ + z*halfX};
        quad[3] = {1, 1, centerX + x*halfX, centerY - halfY, centerZ + z*halfX};
        sceGumDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                       GU_TRANSFORM_3D, 4, nullptr, quad);
    }

    const uint8_t* Texture(const LightningElectricParticle& style, LightningBank::TextureMap map,
                           const LightningElectricParticle::Pose& pose)
    {
        if (map.pixels.empty()) return nullptr;
        const auto name = pose.texture.texture;
        auto slot = std::find_if(electricTextures_.begin(), electricTextures_.end(), [&](const auto& entry) {
            return entry.name == name;
        });
        if (slot != electricTextures_.end()) return slot->pixels.get();

        slot = std::find_if(electricTextures_.begin(), electricTextures_.end(),
                            [](const auto& entry) { return !entry.pixels; });
        if (slot == electricTextures_.end()) return nullptr;
        slot->pixels.reset(static_cast<uint8_t*>(memalign(64, map.pixels.size())));
        if (!slot->pixels) return nullptr;
        slot->name = name;
        auto opaque = pose;
        opaque.color[3] = 255;
        for (unsigned i = 0; i < map.pixels.size(); i += 4) {
            const auto& p = map.pixels;
            const auto rgba = style.Shade({p[i], p[i+1], p[i+2], p[i+3]}, opaque);
            std::copy(rgba.begin(), rgba.end(), slot->pixels.get() + i);
        }
        sceKernelDcacheWritebackRange(slot->pixels.get(), map.pixels.size());
        return slot->pixels.get();
    }

    static void Begin()
    {
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xffffffffu);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexOffset(0, 0);
        sceGuTexScale(1, 1);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    }
};

}
