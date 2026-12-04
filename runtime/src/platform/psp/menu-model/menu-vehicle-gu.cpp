#include "menu-vehicle-gu.h"

#include <bit>
#include <bitset>
#include <pspgu.h>
#include <pspkernel.h>

namespace PspMenuPreview {
namespace {
const VehicleLayer& BaseLayer(const VehiclePart& part)
{
    for (const auto& layer : std::span(part.layers).first(part.layerCount))
        if (layer.sampler[1] == 0) return layer;
    return part.layers[0];
}

constexpr unsigned TextureVariants = 64 * 4;

unsigned TextureKey(const VehicleLayer& layer)
{
    return layer.sampler[0] * 4 + (layer.sampler[2] == 2) * 2 + (layer.sampler[3] == 2);
}

unsigned Dimension(unsigned source, unsigned wrap)
{
    return source * (wrap == 2 ? 2 : 1);
}

size_t AlignedTextureBytes(unsigned width, unsigned height, unsigned pixelBytes)
{
    return (width * height * pixelBytes + 63u) & ~size_t(63);
}
} // namespace

size_t VehicleVertexCount(const VehicleAssets& asset)
{
    size_t count = 0;
    for (const auto& part : std::span(asset.parts).first(asset.partCount))
        count += part.triangles * 3u;
    return count;
}

size_t VehicleTextureBytes(const VehicleAssets& asset)
{
    size_t count = 0;
    std::bitset<TextureVariants> texturesSeen;
    for (const auto& part : std::span(asset.parts).first(asset.partCount)) {
        const auto& layer = BaseLayer(part);
        if (layer.sampler.empty()) return 0;
        const unsigned key = TextureKey(layer);
        if (texturesSeen[key]) continue;
        texturesSeen.set(key);
        const auto& texture = asset.textures[layer.sampler[0]];
        count += AlignedTextureBytes(Dimension(texture.width, layer.sampler[2]),
                                     Dimension(texture.height, layer.sampler[3]), asset.texturePixelBytes);
    }
    return count;
}

bool PrepareVehicleDraw(const VehicleAssets& asset, std::span<uint8_t> textureStorage, VehicleDraw& draw)
{
    if ((reinterpret_cast<uintptr_t>(textureStorage.data()) & 63u) ||
        draw.vertices.size() != VehicleVertexCount(asset) ||
        textureStorage.size() != VehicleTextureBytes(asset)) return false;

    auto vertexStorage = draw.vertices;
    std::array<const uint8_t*, TextureVariants> prepared{};
    draw.count = asset.partCount;
    for (unsigned i = 0; i < asset.partCount; ++i) {
        const auto& part = asset.parts[i];
        const auto& layer = BaseLayer(part);
        if (layer.sampler.empty()) return false;
        const auto& texture = asset.textures[layer.sampler[0]];
        const unsigned wrapU = layer.sampler[2], wrapV = layer.sampler[3];
        const unsigned width = Dimension(texture.width, wrapU), height = Dimension(texture.height, wrapV);
        if (width > 512 || height > 512) return false;

        const unsigned pixelBytes = asset.texturePixelBytes;
        auto& pixels = prepared[TextureKey(layer)];
        if (!pixels) {
            pixels = textureStorage.data();
            const unsigned sourceRowBytes = texture.width * pixelBytes;
            for (unsigned y = 0; y < height; ++y) {
                const unsigned row = y < texture.height ? y : height - 1 - y;
                auto* output = textureStorage.data() + y * width * pixelBytes;
                std::memcpy(output, texture.pixels.data() + row * sourceRowBytes, sourceRowBytes);
                for (unsigned x = texture.width; x < width; ++x)
                    std::memcpy(output + x * pixelBytes, output + (width - 1 - x) * pixelBytes, pixelBytes);
            }
            const size_t bytes = AlignedTextureBytes(width, height, pixelBytes);
            sceKernelDcacheWritebackRange(textureStorage.data(), bytes);
            textureStorage = textureStorage.subspan(bytes);
        }

        const unsigned count = part.triangles * 3u;
        const unsigned format = pixelBytes == 4 ? GU_PSM_8888 : (texture.alpha ? GU_PSM_4444 : GU_PSM_5650);
        const bool normalCoordinates = layer.sampler[1] == 1;
        draw.parts[i] = {pixels, width, height, format, count, wrapU, wrapV,
                         part.cull, normalCoordinates, bool(part.blend)};

        const float uScale = wrapU == 2 ? .5f : 1.0f, vScale = wrapV == 2 ? .5f : 1.0f;
        TrophyReader indices(part.indices), normals(part.normals), uv(layer.uv);
        for (auto& vertex : vertexStorage.first(count)) {
            const unsigned position = indices.U16() * 12u;
            TrophyReader xyz(part.positions.subspan(position, 12));
            vertex = {normalCoordinates ? 0.0f : std::bit_cast<float>(uv.U32()) * uScale,
                      normalCoordinates ? 0.0f : std::bit_cast<float>(uv.U32()) * vScale,
                      std::bit_cast<float>(normals.U32()), std::bit_cast<float>(normals.U32()),
                      std::bit_cast<float>(normals.U32()), std::bit_cast<float>(xyz.U32()),
                      std::bit_cast<float>(xyz.U32()), std::bit_cast<float>(xyz.U32())};
        }
        vertexStorage = vertexStorage.subspan(count);
    }
    sceKernelDcacheWritebackRange(draw.vertices.data(), draw.vertices.size_bytes());
    return true;
}

void DrawVehicleBase(const VehicleDraw& draw, const GuMatrix& normalToUv)
{
    alignas(16) ScePspFMatrix4 matrix;
    static_assert(sizeof(matrix) == sizeof(normalToUv));
    std::memcpy(&matrix, normalToUv.columns.data(), sizeof(matrix));
    sceGuSetMatrix(GU_TEXTURE, &matrix);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    auto vertices = draw.vertices;
    for (const auto& part : std::span(draw.parts).first(draw.count)) {
        if (part.cull && part.cull < 3) {
            sceGuEnable(GU_CULL_FACE);
            sceGuFrontFace(part.cull == 2 ? GU_CCW : GU_CW);
        } else {
            sceGuDisable(GU_CULL_FACE);
        }
        if (part.blend) {
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        } else {
            sceGuDisable(GU_BLEND);
        }
        sceGuTexMode(part.format, 0, 0, GU_FALSE);
        sceGuTexImage(0, part.width, part.height, part.width, part.pixels);
        sceGuTexWrap(part.uWrap ? GU_REPEAT : GU_CLAMP, part.vWrap ? GU_REPEAT : GU_CLAMP);
        sceGuTexMapMode(part.normalCoordinates ? GU_TEXTURE_MATRIX : GU_TEXTURE_COORDS, 0, 0);
        if (part.normalCoordinates) sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
        if (part.cull != 3)
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_NORMAL_32BITF | GU_VERTEX_32BITF |
                                         GU_TRANSFORM_3D, part.count, nullptr, vertices.data());
        vertices = vertices.subspan(part.count);
    }
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_BLEND);
}
} // namespace PspMenuPreview
