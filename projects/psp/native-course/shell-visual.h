#pragma once

#include "banana-visual.h"

#include <cstdlib>
#include <malloc.h>

namespace ShellVisual {
using BananaVisual::Instance;
using BananaVisual::SourceVertex;
using BananaVisual::Vertex;

struct Header {
    char magic[8];
    uint32_t size, vertexCount, shadowCount, body, shadow, base[3], highlight[3];
    float scaleS, scaleT, translateS, translateT, baseLod, highlightLod;
};

struct BlueHeader {
    char magic[8];
    uint32_t size, bodyCount, wingCount, body, wing, base[3], highlight[3], wingMip[3];
    float scaleS, scaleT, translateS, translateT;
};

static_assert(sizeof(Header) == 76 && sizeof(BlueHeader) == 80);
constexpr unsigned BodyCount = 161 * 3;
constexpr unsigned ShadowCount = 54 * 3;
constexpr unsigned Stride = BananaVisual::ScratchStride;

template <bool Blue = false>
class ShellModel {
    static constexpr unsigned Count = Blue ? 203 * 3 : BodyCount;
    static constexpr unsigned Wings = Blue ? 80 * 3 : 0;
    static constexpr unsigned BaseWidth = Blue ? 128 : 64;
public:
    static constexpr unsigned TriangleCount = (Count + Wings) / 3;

public:
    using RaceAllocate = uint8_t* (*)(void*, size_t);

    bool Load(const char* name, void* race = nullptr, RaceAllocate allocate = nullptr)
    {
        data_.reset();
        auto* file = std::fopen(name, "rb");
        if (!file) return false;
        Header header{};
        bool valid = false;
        unsigned headerSize = sizeof(Header);
        if constexpr (Blue) {
            BlueHeader blue{};
            headerSize = sizeof(blue);
            valid = std::fread(&blue, sizeof(blue), 1, file) == 1 &&
                    std::memcmp(blue.magic, "WCBLUE01", 8) == 0 &&
                    blue.bodyCount == Count && blue.wingCount == Wings && blue.size <= 160 * 1024;
            header.size = blue.size;
            header.body = blue.body;
            wingOffset_ = blue.wing;
            std::copy_n(blue.base, 3, header.base);
            std::copy_n(blue.highlight, 3, header.highlight);
            std::copy_n(blue.wingMip, 3, wingMip_);
            header.scaleS = blue.scaleS;
            header.scaleT = blue.scaleT;
            header.translateS = blue.translateS;
            header.translateT = blue.translateT;
            valid = valid && Fits(header, blue.wing, Wings * sizeof(SourceVertex));
            for (unsigned level = 0; valid && level < 3; ++level)
                valid = Fits(header, blue.wingMip[level], (64 * 64 * 4) >> (2 * level));
        } else {
            valid = std::fread(&header, sizeof(header), 1, file) == 1 &&
                std::memcmp(header.magic, "WCSHELL1", 8) == 0 && header.size <= 48 * 1024 &&
                header.vertexCount == Count && header.shadowCount == ShadowCount &&
                Fits(header, header.shadow, ShadowCount * sizeof(ScePspFVector3));
        }
        valid = valid && Fits(header, header.body, Count * sizeof(SourceVertex));
        for (unsigned level = 0; valid && level < 3; ++level)
            valid = Fits(header, header.base[level], (BaseWidth * BaseWidth * 4) >> (2 * level)) &&
                    Fits(header, header.highlight[level], (32 * 32 * 4) >> (2 * level));
        if (!valid) {
            std::fclose(file);
            return false;
        }
        auto* memory = static_cast<uint8_t*>(memalign(16, header.size));
        const bool ownsMemory = memory != nullptr;
        if (!memory && allocate) memory = allocate(race, header.size);
        Buffer buffer(memory, Free{ownsMemory});
        const bool loaded = buffer &&
            std::fread(buffer.get() + headerSize, 1, header.size - headerSize, file) ==
                header.size - headerSize;
        std::fclose(file);
        if (!loaded) return false;
        header_ = header;
        data_ = std::move(buffer);
        const auto* vertices = Source();
        radius_ = 0.f;
        for (unsigned i = 0; i < Count + Wings; ++i) {
            const auto& v = i < Count ? vertices[i] :
                reinterpret_cast<const SourceVertex*>(data_.get() + wingOffset_)[i - Count];
            radius_ = std::max(radius_, Dot(v.position, v.position));
            uint32_t color;
            std::memcpy(&color, v.color, sizeof(color));
            diffuse_[i] = {v.u, v.v, color, v.position.x, v.position.y, v.position.z};
            coverage_[i] = diffuse_[i];
            coverage_[i].color |= 0xff000000u;
        }
        radius_ = std::sqrt(radius_);
        sceKernelDcacheWritebackRange(data_.get(), header_.size);
        sceKernelDcacheWritebackRange(diffuse_.data(), sizeof(diffuse_));
        sceKernelDcacheWritebackRange(coverage_.data(), sizeof(coverage_));
        return true;
    }

    float Radius() const { return radius_; }

    void ReleaseRaceStorage()
    {
        if (!data_.get_deleter().ownsMemory) data_.reset();
    }

    [[nodiscard]] std::span<const ScePspFVector3> Shadow() const
    {
        if (!data_ || Blue) return {};
        return {reinterpret_cast<const ScePspFVector3*>(data_.get() + header_.shadow), ShadowCount};
    }

    // Source GX stages are texture times raster (RGBA), then highlight times previous alpha (RGB).
    void Draw(std::span<const Instance> poses, ScePspFVector3 cameraRight, ScePspFVector3 cameraUp,
              unsigned scratch, const void* target, uintptr_t edram) const
    {
        if (poses.empty() || !data_) return;
        sceGuDrawBufferList(GU_PSM_8888, reinterpret_cast<void*>(scratch), Stride);
        sceGuPixelMask(0);
        sceGuClearColor(0);
        sceGuClearStencil(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuFrontFace(GU_CCW);
        sceGuEnable(GU_CULL_FACE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexScale(1.f, 1.f);
        sceGuTexOffset(0.f, 0.f);
        LoadTexture(header_.base, BaseWidth, GU_REPEAT, header_.baseLod);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        for (const auto& pose : poses) {
            SetModel(pose);
            Emit(diffuse_.data(), Count);
        }
        if constexpr (Blue) {
            LoadTexture(wingMip_, 64, GU_CLAMP, 0.f);
            for (const auto& pose : poses) {
                SetModel(pose);
                Emit(diffuse_.data() + Count, Wings);
            }
        }

        sceGuDepthFunc(GU_EQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuPixelMask(0xff000000u);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_DST_ALPHA, GU_FIX, 0, 0xffffffffu);
        LoadTexture(header_.highlight, 32, GU_CLAMP, header_.highlightLod);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
        sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
        for (const auto& pose : poses) {
            SetHighlightProjection(pose, cameraRight, cameraUp);
            SetModel(pose);
            sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF |
                            GU_VERTEX_32BITF | GU_TRANSFORM_3D, Count, nullptr, Source());
        }

        // The original body is opaque. Mark every depth-tested fragment for the 5650 resolve.
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_TEXTURE_2D);
        sceGuPixelMask(0x00ffffffu);
        sceGuStencilFunc(GU_ALWAYS, 255, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
        sceGuEnable(GU_STENCIL_TEST);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadIdentity();
        sceGumMatrixMode(GU_MODEL);
        for (const auto& pose : poses) {
            SetModel(pose);
            Emit(coverage_.data(), Count + Wings);
        }
        sceGuPixelMask(0);
        sceGuDisable(GU_STENCIL_TEST);
        sceGuDrawBufferList(GU_PSM_5650, const_cast<void*>(target), Stride);
        sceGuTexFlush();
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_DEPTH_TEST);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GREATER, 0, 255);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        Resolve(edram + scratch, 0, 256, 256);
        Resolve(edram + scratch + 256 * Stride * 4, 256, 16, 32);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGumLoadIdentity();
    }

private:
    struct Free {
        bool ownsMemory;
        void operator()(uint8_t* buffer) const { if (ownsMemory) std::free(buffer); }
    };
    using Buffer = std::unique_ptr<uint8_t, Free>;

    static bool Fits(const Header& h, unsigned offset, unsigned bytes)
    {
        return offset >= sizeof(Header) && !(offset & 15) && offset <= h.size && bytes <= h.size - offset;
    }

    const SourceVertex* Source() const
    {
        return reinterpret_cast<const SourceVertex*>(data_.get() + header_.body);
    }

    static float Dot(ScePspFVector3 a, ScePspFVector3 b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    void SetHighlightProjection(const Instance& pose, ScePspFVector3 right, ScePspFVector3 up) const
    {
        const float s = .5f * header_.scaleS, t = -.5f * header_.scaleT;
        ScePspFMatrix4 matrix{
            {s * Dot(pose.right, right), t * Dot(pose.right, up), 0.f, 0.f},
            {s * Dot(pose.up, right), t * Dot(pose.up, up), 0.f, 0.f},
            {s * Dot(pose.forward, right), t * Dot(pose.forward, up), 0.f, 0.f},
            {s + header_.translateS, -t + header_.translateT, 1.f, 1.f}};
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadMatrix(&matrix);
        sceGumMatrixMode(GU_MODEL);
    }

    void LoadTexture(const uint32_t (&mips)[3], unsigned size, int wrap, float lod) const
    {
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888, 2, 0, GU_FALSE);
        for (unsigned i = 0; i < 3; ++i)
            sceGuTexImage(i, size >> i, size >> i, size >> i, data_.get() + mips[i]);
        sceGuTexWrap(wrap, wrap);
        sceGuTexFilter(GU_LINEAR_MIPMAP_LINEAR, GU_LINEAR);
        sceGuTexLevelMode(GU_TEXTURE_AUTO, lod);
    }

    static void SetModel(const Instance& p)
    {
        const float s = p.scale;
        ScePspFMatrix4 matrix{{p.right.x*s, p.right.y*s, p.right.z*s, 0.f},
            {p.up.x*s, p.up.y*s, p.up.z*s, 0.f}, {p.forward.x*s, p.forward.y*s, p.forward.z*s, 0.f},
            {p.position.x, p.position.y, p.position.z, 1.f}};
        sceGumLoadMatrix(&matrix);
    }

    static void Emit(const Vertex* vertices, unsigned count)
    {
        sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                        count, nullptr, vertices);
    }

    static void Resolve(uintptr_t pixels, unsigned row, unsigned height, unsigned textureHeight)
    {
        struct Sprite { float u, v, x, y, z; };
        auto* vertices = static_cast<Sprite*>(sceGuGetMemory(2 * sizeof(Sprite)));
        vertices[0] = {0, 0, 0, float(row), 0};
        vertices[1] = {480, float(height), 480, float(row + height), 0};
        sceGuTexImage(0, Stride, textureHeight, Stride, reinterpret_cast<void*>(pixels));
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       2, nullptr, vertices);
    }

    Header header_{};
    float radius_ = 0.f;
    Buffer data_{nullptr, Free{true}};
    unsigned wingOffset_ = 0;
    uint32_t wingMip_[3]{};
    alignas(16) std::array<Vertex, Count + Wings> diffuse_{}, coverage_{};
};
using Model = ShellModel<>;
using BlueModel = ShellModel<true>;
}
