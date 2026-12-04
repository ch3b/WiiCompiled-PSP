#include "trophy-preview.h"
#include "trophy-surface.h"
#include "kinoko-camera.h"
#include "menu-preview-camera.h"

#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <cstdio>
#include <malloc.h>

namespace PspMenuPreview {
namespace {
void SetMatrix(int mode, const GuMatrix& value)
{
    static_assert(sizeof(ScePspFMatrix4) == sizeof(GuMatrix));
    alignas(16) ScePspFMatrix4 matrix;
    std::memcpy(&matrix, value.columns.data(), sizeof(matrix));
    sceGuSetMatrix(mode, &matrix);
}

void DrawReflections(const TrophyAssets& assets, const WiiViewMatrix& pose,
                     const TrophyReflections& reflections, std::span<const TrophyNormalVertex> normals)
{
    sceGuEnable(GU_BLEND);
    sceGuDepthFunc(GU_EQUAL);
    sceGuDepthMask(GU_TRUE);
    sceGuStencilOp(GU_KEEP, GU_KEEP, GU_KEEP);
    sceGuPixelMask(0xff000000u);
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
    sceGuTexProjMapMode(GU_NORMAL);
    for (unsigned partIndex = 0; partIndex < assets.partCount; ++partIndex) {
        const auto& part = assets.parts[partIndex];
        const unsigned count = part.triangles * 3;
        const unsigned mapIndex = reflections.parts[partIndex];
        if (mapIndex != 255) {
            const auto& map = reflections.maps[mapIndex];
            TrophyReader sampler(part.layer[1].sampler.subspan(8));
            const float sx = std::bit_cast<float>(sampler.U32()) * .5f;
            const float sy = std::bit_cast<float>(sampler.U32()) * -.5f;
            const GuMatrix normalToUv{{pose[0] * sx, pose[4] * sy, 0, 0,
                                       pose[1] * sx, pose[5] * sy, 0, 0,
                                       pose[2] * sx, pose[6] * sy, 0, 0,
                                       .5f, .5f, 1, 1}};
            SetMatrix(GU_TEXTURE, normalToUv);
            for (unsigned sign = 0; sign < 2; ++sign) {
                sceGuBlendFunc(sign ? GU_REVERSE_SUBTRACT : GU_ADD, GU_FIX, GU_FIX,
                               0xffffffu, 0xffffffu);
                sceGuTexImage(0, map.width, map.height, map.width, map.pixels[sign]);
                sceGuDrawArray(GU_TRIANGLES, GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                               count, nullptr, normals.data());
            }
        }
        normals = normals.subspan(count);
    }
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
    sceGuPixelMask(0);
    sceGuDepthMask(GU_FALSE);
}

bool DrawTrophy(const TrophyAssets& assets, unsigned frame,
                const GuMatrix& projection, const GuMatrix& view,
                std::span<const TrophyVertex> vertices,
                std::span<const void* const> texturePixels,
                const TrophyReflections& reflections, std::span<const TrophyNormalVertex> normals)
{
    if (!assets.frameCount || vertices.size() != TrophyVertexCount(assets) ||
        texturePixels.size() != assets.textureCount || normals.size() != vertices.size())
        return false;

    WiiViewMatrix pose{};
    TrophyReader poseReader(assets.poses.subspan(frame % assets.frameCount * 48u, 48));
    for (auto& value : pose)
        value = std::bit_cast<float>(poseReader.U32());
    auto placed = pose;
    for (auto& component : placed) component *= Kinoko::Scale;
    placed[7] += Kinoko::Y;
    SetMatrix(GU_PROJECTION, projection);
    SetMatrix(GU_VIEW, view);
    SetMatrix(GU_MODEL, ConvertWiiView(placed));

    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    for (const auto& part : std::span(assets.parts).first(assets.partCount)) {
        const auto& layer = part.layer[0];
        const auto& texture = assets.textures[layer.texture];
        sceGuTexWrap(layer.sampler[2] ? GU_REPEAT : GU_CLAMP,
                     layer.sampler[3] ? GU_REPEAT : GU_CLAMP);
        sceGuTexImage(0, texture.width, texture.height, texture.width, texturePixels[layer.texture]);
        const unsigned count = part.triangles * 3;
        sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                                         GU_TRANSFORM_3D, count, nullptr, vertices.data());
        vertices = vertices.subspan(count);
    }
    DrawReflections(assets, pose, reflections, normals);
    return true;
}
struct TrophyPane {
    float left, top, width, height;
    unsigned opacity;
};

bool CompositeTrophy(const TrophyAssets& assets, unsigned frame,
                         const GuMatrix& projection, const GuMatrix& view,
                         std::span<const TrophyVertex> vertices,
                         std::span<const void* const> texturePixels,
                         const TrophyReflections& reflections, std::span<const TrophyNormalVertex> normals,
                         void* menuBuffer, const TrophyPane& pane)
{
    using Surface = TrophySurface;
    auto* sprite = static_cast<TrophyVertex*>(sceGuGetMemory(2 * sizeof(TrophyVertex)));
    if (!sprite) return false;
    auto* color = reinterpret_cast<void*>(Surface::ColorOffset);
    auto* depth = reinterpret_cast<void*>(Surface::DepthOffset);
    const auto* texels = static_cast<const uint8_t*>(sceGeEdramGetAddr()) + Surface::ColorOffset;

    // GE stencil shares the render target's alpha lane. Clear to zero and mark
    // only covered fragments opaque so the pane can apply its authored opacity.
    sceGuDrawBufferList(GU_PSM_8888, color, Surface::Stride);
    sceGuDepthBuffer(depth, Surface::Stride);
    sceGuOffset(2048 - Surface::Width / 2, 2048 - Surface::Height / 2);
    sceGuViewport(2048, 2048, Surface::Width, Surface::Height);
    sceGuScissor(0, 0, Surface::Width, Surface::Height);
    sceGuClearColor(0);
    sceGuClearStencil(0);
    sceGuClearDepth(0);
    sceGuDepthRange(65535, 0);
    sceGuDepthMask(GU_FALSE);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDisable(GU_BLEND);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuStencilFunc(GU_ALWAYS, 255, 255);
    sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
    sceGuEnable(GU_STENCIL_TEST);
    const bool drawn = DrawTrophy(assets, frame, projection, view, vertices, texturePixels, reflections, normals);

    sceGuDrawBufferList(GU_PSM_8888, menuBuffer, Surface::Stride);
    sceGuOffset(2048 - 480 / 2, 2048 - 272 / 2);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuScissor(0, 0, 480, 272);
    sceGuDisable(GU_STENCIL_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    if (!drawn) return false;

    const uint32_t rgba = 0xffffffu | (uint32_t(pane.opacity) << 24);
    sprite[0] = {0, 0, rgba, pane.left, pane.top, 0};
    sprite[1] = {Surface::Width, Surface::Height, rgba, pane.left + pane.width, pane.top + pane.height, 0};
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexImage(0, Surface::Stride, Surface::TextureHeight, Surface::Stride, texels);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFlush();
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                                    GU_TRANSFORM_2D, 2, nullptr, sprite);
    return true;
}
} // namespace

bool TrophyPreview::Load(const char* meshPath, const char* posePath, const char* reflectionPath)
{
    if (Ready()) return true;
    const auto read = [](const char* path, size_t max, auto& storage) -> TrophyBytes {
        const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path, "rb"), std::fclose);
        if (!file || std::fseek(file.get(), 0, SEEK_END) != 0) return {};
        const auto size = std::ftell(file.get());
        if (size <= 0 || size_t(size) > max || std::fseek(file.get(), 0, SEEK_SET) != 0) return {};
        storage.reset(static_cast<uint8_t*>(memalign(64, size)));
        if (!storage || std::fread(storage.get(), 1, size, file.get()) != size_t(size)) return {};
        return {storage.get(), size_t(size)};
    };
    loadStage_ = 1;
    const auto mesh = read(meshPath, 640 * 1024, mesh_);
    if (mesh.empty()) return false;
    loadStage_ = 2;
    const auto pose = read(posePath, 16 * 1024, pose_);
    if (!assets_.Read(mesh, pose)) return false;

    loadStage_ = 3;
    const size_t count = TrophyVertexCount(assets_);
    const size_t vertexBytes = count * sizeof(TrophyVertex);
    std::unique_ptr<TrophyVertex, Free> vertices(static_cast<TrophyVertex*>(memalign(64, vertexBytes)));
    if (!vertices || !BuildTrophyBase(assets_, {vertices.get(), count})) return false;

    loadStage_ = 4;
    const size_t normalBytes = count * sizeof(TrophyNormalVertex);
    normals_.reset(static_cast<TrophyNormalVertex*>(memalign(64, normalBytes)));
    if (!normals_) return false;
    loadStage_ = 8;
    if (!BuildTrophyNormals(assets_, {vertices.get(), count}, {normals_.get(), count})) return false;

    loadStage_ = 5;
    std::unique_ptr<uint8_t, Free> reflectionFile;
    const auto reflectionData = read(reflectionPath, 512 * 1024, reflectionFile);
    TrophyReader reflection(reflectionData);
    if (!reflection.Magic("WCTRE001") || reflection.U32() != assets_.partCount) return false;
    const unsigned maps = reflection.U32();
    if (!maps || maps > reflections_.maps.size()) return false;
    for (unsigned i = 0; i < assets_.partCount; ++i) {
        const unsigned id = reflection.U8();
        if (assets_.parts[i].stages > 1 ? id >= maps : id != 255) return false;
        reflections_.parts[i] = id;
    }
    loadStage_ = 6;
    const size_t reflectionCapacity = reflectionData.size() + 2 * maps * 63;
    reflectionTexels_.reset(static_cast<uint8_t*>(memalign(64, reflectionCapacity)));
    if (!reflectionTexels_) return false;
    size_t reflectionOffset = 0;
    for (auto& map : std::span(reflections_.maps).first(maps)) {
        map.width = reflection.U16();
        map.height = reflection.U16();
        if (!std::has_single_bit(map.width) || !std::has_single_bit(map.height) ||
            map.width > 256 || map.height > 256)
            return false;
        const size_t size = map.width * map.height * 4u;
        for (auto& target : map.pixels) {
            const auto pixels = reflection.Take(size);
            if (pixels.empty() || reflectionOffset + ((size + 63) & ~size_t(63)) > reflectionCapacity) return false;
            auto* destination = reflectionTexels_.get() + reflectionOffset;
            std::memcpy(destination, pixels.data(), size);
            target = destination;
            reflectionOffset += (size + 63) & ~size_t(63);
        }
    }
    if (!reflection.Done()) return false;
    reflectionFile.reset();
    sceKernelDcacheWritebackRange(reflectionTexels_.get(), reflectionOffset);
    sceKernelDcacheWritebackRange(normals_.get(), normalBytes);

    loadStage_ = 7;
    const auto textures = std::span(assets_.textures).first(assets_.textureCount);
    size_t textureBytes = 0;
    for (const auto& texture : textures)
        textureBytes += (texture.pixels.size() + 63) & ~size_t(63);
    textures_.reset(static_cast<uint8_t*>(memalign(64, textureBytes)));
    if (!textures_) return false;

    size_t offset = 0;
    for (unsigned index = 0; index < textures.size(); ++index) {
        const auto pixels = textures[index].pixels;
        auto* destination = textures_.get() + offset;
        texturePixels_[index] = destination;
        std::memcpy(destination, pixels.data(), pixels.size());
        offset += (pixels.size() + 63) & ~size_t(63);
    }
    sceKernelDcacheWritebackRange(textures_.get(), textureBytes);
    sceKernelDcacheWritebackRange(vertices.get(), vertexBytes);
    for (unsigned i = 0; i < assets_.partCount; ++i) {
        auto& part = assets_.parts[i];
        if (part.stages > 1) {
            auto& sampler = reflectionSamplers_[i];
            std::memcpy(sampler.data(), part.layer[1].sampler.data(), sampler.size());
            part.layer[1].sampler = sampler;
        }
        part.positions = part.indices = part.normals = part.registers = part.tev = {};
    }
    for (auto& texture : std::span(assets_.textures).first(assets_.textureCount)) texture.pixels = {};
    mesh_.reset();
    vertices_ = std::move(vertices);
    loadStage_ = 0;
    return true;
}

bool TrophyPreview::Draw(unsigned ticks, void* drawBuffer) const
{
    if (!Ready()) return true;
    const unsigned frame = (ticks % (assets_.frameCount * 5)) * 2 / 5;
    return CompositeTrophy(assets_, frame, Kinoko::Projection, Kinoko::View,
                               {vertices_.get(), TrophyVertexCount(assets_)},
                               std::span(texturePixels_).first(assets_.textureCount),
                               reflections_, {normals_.get(), TrophyVertexCount(assets_)},
                               drawBuffer, {127.77328f, 0, 350.76923f, 272, 80});
}
} // namespace PspMenuPreview
