#pragma once

#include "race-driver-pose.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <memory>

namespace BulletVisual {

enum class Clip { Wait, Count };

class Model {
public:
    bool Load()
    {
        if (bytes_) return true;
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen("kart_killer.psp", "rb"), &std::fclose);
        Header header{};
        if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
            std::memcmp(header.magic, "WCKILL01", 8) || header.size > 600000 ||
            header.parts != parts_.size() || header.textures != textures_.size() ||
            header.textureTable != sizeof(Header) + sizeof(parts_) ||
            header.textureTable + sizeof(textures_) > header.size ||
            !Contains(header.size, header.rig, header.rigSize))
            return false;
        Bytes bytes(static_cast<uint8_t*>(memalign(64, header.size)), &std::free);
        if (!bytes || std::fseek(file.get(), 0, SEEK_SET) != 0 ||
            std::fread(bytes.get(), header.size, 1, file.get()) != 1 || std::fgetc(file.get()) != EOF)
            return false;
        std::memcpy(parts_.data(), bytes.get() + sizeof(Header), sizeof(parts_));
        std::memcpy(textures_.data(), bytes.get() + header.textureTable, sizeof(textures_));
        if (!rig_.Open(std::span(bytes.get(), header.size).subspan(header.rig, header.rigSize)) ||
            rig_.BoneCount() != 3)
            return false;
        unsigned total = 0;
        for (unsigned i = 0; i < parts_.size(); ++i) {
            const auto& part = parts_[i];
            if (part.material != i || !part.count || part.count % 3 ||
                !Contains(header.size, part.offset, uint64_t(part.count) * sizeof(SourceVertex)))
                return false;
            const auto* vertices = reinterpret_cast<const SourceVertex*>(bytes.get() + part.offset);
            for (const auto& vertex : std::span(vertices, part.count))
                if (vertex.bone >= rig_.BoneCount()) return false;
            total += part.count;
        }
        constexpr std::array<unsigned, 4> sides{256, 64, 64, 64};
        for (unsigned i = 0; i < sides.size(); ++i) {
            const auto& texture = textures_[i];
            if (texture.width != sides[i] || texture.height != sides[i] ||
                !Contains(header.size, texture.offset, uint64_t(texture.width) * texture.height * 4))
                return false;
        }
        Bytes vertices(static_cast<uint8_t*>(memalign(64, total * sizeof(Vertex))), &std::free);
        if (!vertices) return false;
        sceKernelDcacheWritebackRange(bytes.get(), header.size);
        vertices_ = std::move(vertices);
        bytes_ = std::move(bytes);
        return true;
    }

    unsigned Draw(ScePspFMatrix4 matrix, unsigned age, ScePspFVector3 cameraRight, ScePspFVector3 cameraUp) const
    {
        std::array<Rig::Matrix, 3> palette;
        if (!bytes_ || !rig_.Sample(Clip::Wait, float(age % 119), palette)) return 0;
        auto* v = reinterpret_cast<Vertex*>(vertices_.get());
        const auto* body = v + parts_[0].count;
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadMatrix(&matrix);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuFrontFace(GU_CCW);
        sceGuEnable(GU_CULL_FACE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        TextureAt(0, GU_REPEAT);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
        unsigned triangles = 0;
        for (const auto& part : parts_) {
            const auto* source = reinterpret_cast<const SourceVertex*>(bytes_.get() + part.offset);
            for (unsigned i = 0; i < part.count; ++i) {
                const auto& item = source[i];
                const auto& skin = palette[item.bone];
                auto point = skin.multVector33(item.point);
                point += Rig::Vector{skin[0, 3], skin[1, 3], skin[2, 3]} * .01f;
                v[i] = {item.u, item.v, item.rgba, skin.multVector33(item.normal), point};
            }
            sceKernelDcacheWritebackRange(v, part.count * sizeof(Vertex));
            Emit(v, part.count);
            triangles += part.count / 3;
            v += part.count;
        }

        // kill_body_mat adds the view-dependent texture times TEV register A0 (159/255).
        const auto localProjection = [&](ScePspFVector3 camera, float scale) -> ScePspFVector4 {
            const auto dot = [&](const ScePspFVector4& axis) {
                return (axis.x * camera.x + axis.y * camera.y + axis.z * camera.z) * scale;
            };
            return {dot(matrix.x), dot(matrix.y), dot(matrix.z), .5f};
        };
        const auto u = localProjection(cameraRight, .5f);
        const auto t = localProjection(cameraUp, -.5f);
        ScePspFMatrix4 projection{{u.x, t.x, 0, 0}, {u.y, t.y, 0, 0},
            {u.z, t.z, 0, 0}, {u.w, t.w, 0, 1}};
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadMatrix(&projection);
        sceGumMatrixMode(GU_MODEL);
        sceGuDepthFunc(GU_EQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xff9f9f9fu, 0xffffffffu);
        TextureAt(1, GU_CLAMP);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
        sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
        Emit(body, parts_[1].count);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_CULL_FACE);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGumMatrixMode(GU_TEXTURE);
        sceGumLoadIdentity();
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();
        return triangles + parts_[1].count / 3;
    }

private:
    using Rig = RaceFx::SkeletalRig<Clip>;
    using Bytes = std::unique_ptr<uint8_t, decltype(&std::free)>;
    struct Header { char magic[8]; uint32_t size, parts, textures, textureTable, rig, rigSize; };
    struct Part { uint32_t material, count, offset; };
    struct Texture { uint32_t width, height, offset; };
    struct SourceVertex {
        float u, v;
        Rig::Vector point, normal;
        uint32_t rgba;
        uint8_t bone;
        uint8_t padding[3];
    };
    struct Vertex { float u, v; uint32_t color; Rig::Vector normal, point; };
    static_assert(sizeof(SourceVertex) == 40 && sizeof(Vertex) == 36);

    static bool Contains(uint32_t size, uint32_t offset, uint64_t bytes)
    {
        return offset % 16 == 0 && offset <= size && bytes <= size - offset;
    }

    static void Emit(const Vertex* vertices, unsigned count)
    {
        sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF |
                        GU_VERTEX_32BITF | GU_TRANSFORM_3D, count, nullptr, vertices);
    }

    void TextureAt(unsigned index, int wrap) const
    {
        const auto& texture = textures_[index];
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuTexImage(0, texture.width, texture.height, texture.width, bytes_.get() + texture.offset);
        sceGuTexWrap(wrap, wrap);
    }

    Bytes bytes_{nullptr, &std::free};
    Bytes vertices_{nullptr, &std::free};
    Rig rig_;
    std::array<Part, 3> parts_{};
    std::array<Texture, 4> textures_{};
};

}
