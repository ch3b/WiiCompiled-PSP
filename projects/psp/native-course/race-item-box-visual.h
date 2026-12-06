#pragma once

#include "item-box-srt.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <memory>

namespace ItemBoxVisual {

class Model {
public:
    bool Load(bool distant = false, void* context = nullptr,
              uint8_t* (*allocate)(void*,size_t) = nullptr)
    {
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen(distant ? "itembox-distant.psp" : "itembox-high.psp", "rb"), &std::fclose);
        Header h{};
        const unsigned imageCount = distant ? 3 : images_.size();
        const unsigned imageBytes = imageCount * sizeof(Image);
        if (!file || std::fread(&h, sizeof(h), 1, file.get()) != 1) return false;
        const bool distantGx = distant && std::memcmp(h.magic, "WCBOXLO2", 8) == 0;
        if ((!distantGx && std::memcmp(h.magic, distant ? "WCBOXLO1" : "WCBOXHI1", 8)) ||
            h.size > (distantGx ? 220000u : 200000u) ||
            h.parts != parts_.size() || h.images != imageCount || h.textureTable != sizeof(h) + sizeof(parts_) ||
            h.size < h.textureTable + imageBytes)
            return false;
        Bytes data(nullptr, &std::free);
        if (!(distantGx && allocate)) data.reset(static_cast<uint8_t*>(memalign(64, h.size)));
        auto* blob = distantGx && allocate ? allocate(context, h.size) : data.get();
        if (!blob || std::fseek(file.get(), 0, SEEK_SET) != 0 ||
            std::fread(blob, h.size, 1, file.get()) != 1 || std::fgetc(file.get()) != EOF)
            return false;
        std::memcpy(parts_.data(), blob + sizeof(h), sizeof(parts_));
        std::memcpy(images_.data(), blob + h.textureTable, imageBytes);
        constexpr std::array<unsigned, 3> counts{564, 564, 6}, cull{1, 2, 0};
        const std::array<unsigned, 3> writeDepth{1, distant ? 1u : 0u, 1};
        constexpr std::array<unsigned, 6> widths{32, 32, 128, 32, 128, 32};
        constexpr std::array<unsigned, 6> heights{8, 32, 128, 32, 128, 32};
        for (unsigned k = 0; k < parts_.size(); ++k)
            if (parts_[k].count != counts[k] || parts_[k].cull != cull[k] ||
                parts_[k].writeDepth != writeDepth[k] ||
                !Contains(h.size, parts_[k].offset, counts[k] * sizeof(Vertex)))
                return false;
        constexpr std::array<unsigned, 3> distantSizes{16, 256, 32};
        for (unsigned k = 0; k < imageCount; ++k) {
            const unsigned width = distant ? distantSizes[k] : widths[k];
            const unsigned height = distant ? distantSizes[k] : heights[k];
            const unsigned pixelBytes = distant && k == 1 ? 2 : 4;
            if (images_[k].width != width || images_[k].height != height ||
                !Contains(h.size, images_[k].offset, width * height * pixelBytes))
                return false;
        }
        constexpr unsigned mipBytes = (128 * 128 + 64 * 64) * 2;
        if (distantGx && (h.reserved % 16 || h.reserved < images_[1].offset + 256 * 256 * 2 ||
                          !Contains(h.size, h.reserved, mipBytes))) return false;
        distantMips_ = distantGx ? h.reserved : 0;
        sceKernelDcacheWritebackRange(blob, h.size);
        bytes_ = blob;
        ownedBytes_ = std::move(data);
        return true;
    }

    struct Scissor { int left, top, right, bottom; };
    struct Target { const void* framebuffer; uintptr_t edram; unsigned scratch; };

    unsigned DrawDistant(ScePspFMatrix4 shell, ScePspFMatrix4 question) const
    {
        if (!bytes_) return 0;
        sceGuEnable(GU_DEPTH_TEST);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuEnable(GU_CULL_FACE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuFrontFace(GU_CW);
        BindTexture(0, GU_REPEAT);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        Emit(0, shell);

        // Opaque question (priority 128) precedes the additive outer
        // shell (255); both write depth in the distant Wii material.
        sceGuDisable(GU_CULL_FACE);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GEQUAL, 165, 255);
        BindTexture(2, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        Emit(2, question);

        sceGuDisable(GU_ALPHA_TEST);
        sceGuEnable(GU_CULL_FACE);
        sceGuFrontFace(GU_CCW);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xffffffffu, 0xffffffffu);
        if (distantMips_) {
            sceGuTexMode(GU_PSM_5650, 2, 0, GU_FALSE);
            sceGuTexImage(0, 256, 256, 256, bytes_ + images_[1].offset);
            sceGuTexImage(1, 128, 128, 128, bytes_ + distantMips_);
            sceGuTexImage(2, 64, 64, 64, bytes_ + distantMips_ + 128 * 128 * 2);
            sceGuTexWrap(GU_REPEAT, GU_REPEAT);
            sceGuTexFilter(GU_LINEAR_MIPMAP_LINEAR, GU_LINEAR);
            sceGuTexLevelMode(GU_TEXTURE_AUTO, -2.f);
            sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        } else {
            BindTexture(1, GU_REPEAT, GU_PSM_5551);
            sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        }
        Emit(1, shell);
        if (distantMips_) {
            sceGuTexFilter(GU_LINEAR, GU_LINEAR);
            sceGuTexLevelMode(GU_TEXTURE_AUTO, 0.f);
        }

        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_CULL_FACE);
        sceGumLoadIdentity();
        return 378;
    }

    unsigned Draw(ScePspFMatrix4 shell, ScePspFMatrix4 question, ScePspFVector3 right, ScePspFVector3 up,
                  const Scissor& rect, const Target& target, unsigned animationTick) const
    {
        if (!bytes_) return 0;
        sceGuEnable(GU_DEPTH_TEST);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuEnable(GU_CULL_FACE);
        sceGuFrontFace(GU_CW);
        sceGuColor(0xffabababu);
        BindTexture(0, GU_REPEAT);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
        const auto inner = InnerTexture(animationTick);
        SetProjection(shell, right, up, inner.scale, 1.f, 0.f, inner.offsetS, inner.offsetT);
        Emit(0, shell);

        // BRRES routes mat_question through the opaque pass and
        // mat_boxout through the translucent pass. Draw the question
        // before the shell reads its depth and adds the reflection.
        sceGuDisable(GU_CULL_FACE);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GEQUAL, 165, 255);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        BindTexture(5, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        const auto mark = QuestionTexture(animationTick);
        sceGuTexScale(mark.scale, mark.scale);
        sceGuTexOffset(mark.offsetS, mark.offsetT);
        Emit(2, question);
        sceGuTexScale(1.f, 1.f);
        sceGuTexOffset(0.f, 0.f);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_TRUE);
        sceGuEnable(GU_CULL_FACE);
        sceGuFrontFace(GU_CCW);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xffffffffu, 0xffffffffu);
        BindTexture(1, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        SetProjection(shell, right, up, 1.f, 1.f, 0.f, .5f, .5f);
        Emit(1, shell);
        DrawShellNoise(shell, right, up, rect, target);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_CULL_FACE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadIdentity();
        sceGumMatrixMode(GU_MODEL);
        sceGuTexScale(1.f, 1.f);
        sceGuTexOffset(0.f, 0.f);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuColor(0xffffffffu);
        sceGumLoadIdentity();
        return 378 + 3 * 188;
    }

private:
    using Bytes = std::unique_ptr<uint8_t, decltype(&std::free)>;
    struct Header { char magic[8]; uint32_t size, parts, images, textureTable, reserved; };
    struct Part { uint32_t count, offset, cull, writeDepth; };
    struct Image { uint32_t width, height, offset; };
    struct Vertex { float u, v; ScePspFVector3 normal, point; };
    static_assert(sizeof(Vertex) == 32);

    static bool Contains(unsigned size, unsigned offset, unsigned bytes)
    {
        return offset % 16 == 0 && offset <= size && bytes <= size - offset;
    }

    static void SetProjection(const ScePspFMatrix4& model, ScePspFVector3 right, ScePspFVector3 up,
                              float scale, float cosine, float sine,
                              float offsetS, float offsetT)
    {
        const auto basis = [&](const ScePspFVector4& axis) {
            const float s = (axis.x * right.x + axis.y * right.y + axis.z * right.z) * .5f;
            const float t = (axis.x * up.x + axis.y * up.y + axis.z * up.z) * -.5f;
            return ScePspFVector4{scale * (s * cosine + t * sine),
                                 scale * (t * cosine - s * sine), 0.f, 0.f};
        };
        ScePspFMatrix4 projection{basis(model.x), basis(model.y), basis(model.z),
                                  {offsetS, offsetT, 1.f, 1.f}};
        sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
        sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadMatrix(&projection);
        sceGumMatrixMode(GU_MODEL);
    }

    void DrawShellNoise(ScePspFMatrix4& shell, ScePspFVector3 right, ScePspFVector3 up,
                        const Scissor& rect, const Target& target) const
    {
        constexpr unsigned Stride = 512;
        sceGuDrawBufferList(GU_PSM_8888, reinterpret_cast<void*>(target.scratch), Stride);
        sceGuScissor(rect.left, rect.top, rect.right, rect.bottom);
        sceGuClearColor(0);
        sceGuClear(GU_COLOR_BUFFER_BIT);

        // mat_boxout stage 0 is 3/4 times the environment-mapped noise.
        sceGuDisable(GU_BLEND);
        BindTexture(3, GU_REPEAT);
        sceGuColor(0xffbfbfbfu);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
        SetProjection(shell, right, up, .44f, 1.f, 0.f, .22f, .78f);
        Emit(1, shell);

        // Stage 1 subtracts the inverted UV mask and GX's subtract-half
        // bias, then doubles the clamped result on the resolve below.
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_REVERSE_SUBTRACT, GU_FIX, GU_FIX, 0xffffffffu, 0xffffffffu);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        BindTexture(4, GU_REPEAT);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        Emit(1, shell);
        sceGuDisable(GU_TEXTURE_2D);
        sceGuColor(0xff808080u);
        Emit(1, shell);

        sceGuDrawBufferList(GU_PSM_5650, const_cast<void*>(target.framebuffer), Stride);
        sceGuTexFlush();
        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_CULL_FACE);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
        sceGuEnable(GU_FRAGMENT_2X);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xffffffffu, 0xffffffffu);
        const auto address = target.edram + target.scratch;
        Resolve(address, 0, 256, 256, rect);
        Resolve(address + 256 * Stride * 4, 256, 16, 32, rect);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuScissor(0, 0, 480, 272);
        sceGuEnable(GU_DEPTH_TEST);
    }

    static void Resolve(uintptr_t address, int row, int height, int textureHeight, const Scissor& rect)
    {
        const auto start = rect.top > row ? rect.top : row;
        const auto end = rect.bottom < row + height ? rect.bottom : row + height;
        if (end <= start || rect.right <= rect.left) return;
        struct Sprite { float u, v, x, y, z; };
        auto* vertices = static_cast<Sprite*>(sceGuGetMemory(2 * sizeof(Sprite)));
        vertices[0] = {float(rect.left), float(start - row), float(rect.left), float(start), 0.f};
        vertices[1] = {float(rect.right), float(end - row), float(rect.right), float(end), 0.f};
        sceGuTexImage(0, 512, textureHeight, 512, reinterpret_cast<void*>(address));
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       2, nullptr, vertices);
    }

    void BindTexture(unsigned k, int wrap, int format = GU_PSM_8888) const
    {
        const auto& image = images_[k];
        sceGuTexMode(format, 0, 0, GU_FALSE);
        sceGuTexImage(0, image.width, image.height, image.width, bytes_ + image.offset);
        sceGuTexWrap(wrap, wrap);
    }

    void Emit(unsigned i, ScePspFMatrix4& matrix) const
    {
        const auto& part = parts_[i];
        sceGumLoadMatrix(&matrix);
        sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_NORMAL_32BITF | GU_VERTEX_32BITF |
                        GU_TRANSFORM_3D, part.count, nullptr, bytes_ + part.offset);
    }

    const uint8_t* bytes_ = nullptr;
    Bytes ownedBytes_{nullptr, &std::free};
    unsigned distantMips_ = 0;
    std::array<Part, 3> parts_{};
    std::array<Image, 6> images_{};
};

}
