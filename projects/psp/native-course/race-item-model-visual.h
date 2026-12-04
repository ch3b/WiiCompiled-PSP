#pragma once

#include "item-actors/item-model.h"
#include "race-driver-pose.h"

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

namespace ItemModelVisual {

struct TextureView {
    const uint32_t* pixels = nullptr;
    unsigned width = 0, height = 0;
};

template<unsigned N>
struct Clip {
    static constexpr unsigned Count = N;
    unsigned index = 0;
    explicit operator unsigned() const { return index; }
};

template<unsigned ClipCount, unsigned MaxInstances>
class Model {
public:
    using Rig = RaceFx::SkeletalRig<Clip<ClipCount>>;
    using Blend = typename Rig::Blend;

    bool Load(const char* path)
    {
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen(path, "rb"), &std::fclose);
        Header h{};
        if (!file || std::fread(&h, sizeof(h), 1, file.get()) != 1 ||
            std::memcmp(h.magic, "WCITEM04", 8) || h.size > 600000 ||
            h.parts > parts_.size() || !h.parts || h.textures > images_.size() || !h.textures ||
            h.clips != ClipCount || h.bones > Rig::MaxBones || h.textureTable != sizeof(h) + h.parts * sizeof(Part) ||
            h.size < h.textureTable + h.textures * sizeof(Image))
            return false;

        Bytes data(static_cast<uint8_t*>(memalign(64, h.size)));
        if (!data || std::fseek(file.get(), 0, SEEK_SET) != 0 ||
            std::fread(data.get(), h.size, 1, file.get()) != 1 || std::fgetc(file.get()) != EOF)
            return false;
        std::memcpy(parts_.data(), data.get() + sizeof(h), h.parts * sizeof(Part));
        std::memcpy(images_.data(), data.get() + h.textureTable, h.textures * sizeof(Image));
        if constexpr (ClipCount) {
            if (!Contains(h.size, h.rig, h.rigSize) ||
                !rig_.Open(std::span(data.get(), h.size).subspan(h.rig, h.rigSize)) ||
                rig_.BoneCount() != h.bones)
                return false;
        }
        unsigned vertexCount = 0;
        for (const auto& part : std::span(parts_).first(h.parts)) {
            if (!part.count || part.count % 3 || part.texture >= h.textures || part.map > 1 ||
                (part.wrap & ~0xff03u) || part.cull > 2 ||
                !Contains(h.size, part.offset, uint64_t(part.count) * sizeof(SourceVertex)))
                return false;
            const auto* source = reinterpret_cast<const SourceVertex*>(data.get() + part.offset);
            for (const auto& vertex : std::span(source, part.count))
                if (vertex.bone >= h.bones) return false;
            vertexCount += part.count;
        }
        for (const auto& image : std::span(images_).first(h.textures)) {
            if (!Dimension(image.width) || !Dimension(image.height) ||
                !Contains(h.size, image.offset, uint64_t(image.width) * image.height * 4))
                return false;
        }
        sceKernelDcacheWritebackRange(data.get(), h.size);
        vertices_ = {};
        instances_ = 0;
        bytes_ = std::move(data);
        partCount_ = h.parts;
        textureCount_ = h.textures;
        vertexCount_ = vertexCount;
        return true;
    }

    void BeginFrame() { instances_ = 0; }

    TextureView Texture(unsigned index) const
    {
        if (!bytes_ || index >= textureCount_) return {};
        const auto& image = images_[index];
        return {reinterpret_cast<const uint32_t*>(bytes_.get() + image.offset), image.width, image.height};
    }

    unsigned Draw(const KartItem::Model& pose, ScePspFVector3 right, ScePspFVector3 up,
                  unsigned animation = ClipCount, float frame = 0.f,
                  std::span<const TextureView> replacement = {}, const Blend* blend = nullptr)
    {
        if (!bytes_ || instances_ >= MaxInstances) return 0;
        // Static parts can share vertices because the GU receives the transform per instance.
        auto& buffer = vertices_[ClipCount ? instances_ : 0];
        ++instances_;
        const bool needsVertices = !buffer || ClipCount;
        if (!buffer) {
            buffer.reset(static_cast<uint8_t*>(memalign(64, vertexCount_ * sizeof(Vertex))));
            if (!buffer) return 0;
        }

        if (needsVertices) {
            std::array<typename Rig::Matrix, Rig::MaxBones> skin;
            bool useSkin = false;
            if constexpr (ClipCount)
                useSkin = animation < ClipCount && rig_.Sample(Clip<ClipCount>{animation}, frame, skin, {}, blend);
            auto* dest = reinterpret_cast<Vertex*>(buffer.get());
            for (const auto& part : std::span(parts_).first(partCount_)) {
                const auto* source = reinterpret_cast<const SourceVertex*>(bytes_.get() + part.offset);
                for (const auto& vertex : std::span(source, part.count)) {
                    auto point = vertex.point, normal = vertex.normal;
                    if (useSkin) {
                        const auto& matrix = skin[vertex.bone];
                        point = matrix.multVector33(point) + typename Rig::Vector{matrix[0, 3], matrix[1, 3], matrix[2, 3]} * .01f;
                        normal = matrix.multVector33(normal);
                    }
                    *dest++ = {vertex.u, vertex.v, vertex.rgba, normal, point};
                }
            }
            sceKernelDcacheWritebackRange(buffer.get(), vertexCount_ * sizeof(Vertex));
        }

        const float s = pose.scale;
        ScePspFMatrix4 matrix{{pose.right.x * s, pose.right.y * s, pose.right.z * s, 0},
            {pose.up.x * s, pose.up.y * s, pose.up.z * s, 0},
            {pose.rear.x * s, pose.rear.y * s, pose.rear.z * s, 0},
            {pose.position.x, pose.position.y, pose.position.z, 1}};
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadMatrix(&matrix);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexOffset(0, 0);
        sceGuTexScale(1, 1);
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        const auto* start = reinterpret_cast<const Vertex*>(buffer.get());
        unsigned index = 0;
        for (const auto& part : std::span(parts_).first(partCount_)) {
            SetPart(part, pose, right, up);
            const auto image = index < replacement.size() && replacement[index].pixels
                ? replacement[index] : Texture(part.texture);
            sceGuTexImage(0, image.width, image.height, image.width, image.pixels);
            sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF |
                            GU_VERTEX_32BITF | GU_TRANSFORM_3D, part.count, nullptr, start);
            start += part.count;
            ++index;
        }
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_CULL_FACE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadIdentity();
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        return vertexCount_ / 3;
    }

private:
    struct Free { void operator()(uint8_t* p) const { std::free(p); } };
    using Bytes = std::unique_ptr<uint8_t, Free>;
    struct Header { char magic[8]; uint32_t size, parts, textures, textureTable, rig, rigSize, clips, bones; };
    struct Part { uint32_t offset, count, texture, cull, depthWrite, blend, map, wrap; };
    struct Image { uint32_t width, height, offset; };
    struct SourceVertex {
        float u, v;
        typename Rig::Vector point, normal;
        uint32_t rgba;
        uint8_t bone, padding[3];
    };
    struct Vertex { float u, v; uint32_t rgba; typename Rig::Vector normal, point; };
    static_assert(sizeof(SourceVertex) == 40 && sizeof(Vertex) == 36);

    static bool Contains(unsigned size, unsigned offset, uint64_t length)
    {
        return offset % 16 == 0 && offset <= size && length <= size - offset;
    }
    static bool Dimension(unsigned x) { return x && x <= 512 && !(x & (x - 1)); }

    static void SetPart(const Part& part, const KartItem::Model& pose, ScePspFVector3 right, ScePspFVector3 up)
    {
        sceGuDepthMask(part.depthWrite ? GU_FALSE : GU_TRUE);
        if (const auto threshold = part.wrap >> 8) {
            sceGuEnable(GU_ALPHA_TEST);
            sceGuAlphaFunc(GU_GEQUAL, threshold, 255);
        } else sceGuDisable(GU_ALPHA_TEST);
        if (part.cull) {
            sceGuEnable(GU_CULL_FACE);
            sceGuFrontFace(part.cull == 1 ? GU_CW : GU_CCW);
        } else sceGuDisable(GU_CULL_FACE);
        if (part.blend & 1) {
            const int src = (part.blend >> 8 & 255) == 4 ? GU_SRC_ALPHA : GU_FIX;
            const int dst = (part.blend >> 16 & 255) == 5 ? GU_ONE_MINUS_SRC_ALPHA : GU_FIX;
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, src, dst, 0xffffffffu, 0xffffffffu);
        } else sceGuDisable(GU_BLEND);
        sceGuTexWrap(part.wrap & 1 ? GU_REPEAT : GU_CLAMP, part.wrap & 2 ? GU_REPEAT : GU_CLAMP);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        if (!part.map) {
            sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
            return;
        }
        const auto column = [&](ScePspFVector3 axis) -> ScePspFVector4 {
            return { .5f * (axis.x * right.x + axis.y * right.y + axis.z * right.z),
                    -.5f * (axis.x * up.x + axis.y * up.y + axis.z * up.z), 0.f, 0.f};
        };
        ScePspFMatrix4 texture{column(pose.right), column(pose.up), column(pose.rear), {.5f, .5f, 0, 1}};
        sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
        sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadMatrix(&texture);
        sceGumMatrixMode(GU_MODEL);
    }

    Bytes bytes_;
    std::array<Bytes, MaxInstances> vertices_{};
    Rig rig_;
    std::array<Part, 12> parts_{};
    std::array<Image, 12> images_{};
    unsigned partCount_ = 0, textureCount_ = 0, vertexCount_ = 0, instances_ = 0;
};

}
