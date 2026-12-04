#include "menu-vehicle-gu.h"

#include <algorithm>
#include <bit>
#include <bitset>
#include <numbers>
#include <pspge.h>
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
bool ReadEnvironmentTransform(const VehicleLayer& layer, VehicleTexTransform& transform)
{
    if (layer.matrixMode != 0) return false;
    TrophyReader srt(layer.sampler.subspan(8));
    const float scaleS = std::bit_cast<float>(srt.U32());
    const float scaleT = std::bit_cast<float>(srt.U32());
    const float translateS = std::bit_cast<float>(srt.U32());
    const float translateT = std::bit_cast<float>(srt.U32());
    const float angle = std::bit_cast<float>(srt.U32());
    if (!std::isfinite(scaleS) || !std::isfinite(scaleT) ||
        !std::isfinite(translateS) || !std::isfinite(translateT) || !std::isfinite(angle))
        return false;
    transform = VehicleMayaEnvironmentSrt(scaleS, scaleT, angle, translateS, translateT);
    const float uScale = layer.sampler[2] == 2 ? .5f : 1.0f;
    const float vScale = layer.sampler[3] == 2 ? .5f : 1.0f;
    transform.ss *= uScale;
    transform.st *= uScale;
    transform.s *= uScale;
    transform.ts *= vScale;
    transform.tt *= vScale;
    transform.t *= vScale;
    return true;
}

bool ReadReflection(const VehicleAssets& asset, const VehiclePart& part, VehicleDraw::Reflection& reflection)
{
    if (asset.texturePixelBytes != 4 || !DecodeVehicleReflection(part, reflection.material) ||
        !reflection.material.maskScale || !ReadEnvironmentTransform(part.layers[1], reflection.environment))
        return false;
    const auto& layer = part.layers[1];
    const auto& texture = asset.textures[layer.sampler[0]];
    reflection.uWrap = layer.sampler[2];
    reflection.vWrap = layer.sampler[3];
    reflection.width = Dimension(texture.width, reflection.uWrap);
    reflection.height = Dimension(texture.height, reflection.vWrap);
    return reflection.width <= 512 && reflection.height <= 512;
}

} // namespace

VehicleTexTransform VehicleMayaEnvironmentSrt(float scaleS, float scaleT, float degrees,
                                              float translateS, float translateT)
{
    // NW4R Maya mode, general composition case at 8006BBB0.
    const float angle = degrees * (std::numbers::pi_v<float> / 180.0f);
    const float cosine = std::cos(angle), sine = std::sin(angle);
    const float ss = scaleS * cosine, st = scaleS * sine;
    const float ts = -scaleT * sine, tt = scaleT * cosine;
    return {ss, st, -.5f * ss - .5f * st + scaleS * (.5f - translateS),
            ts, tt,  .5f * ts - .5f * tt + scaleT * (translateT - .5f) + 1.0f};
}

GuMatrix ComposeVehicleEnvironment(const GuMatrix& normalToUv, const VehicleTexTransform& transform)
{
    GuMatrix result = normalToUv;
    for (unsigned index = 0; index < 16; index += 4) {
        const float s = normalToUv.columns[index], t = normalToUv.columns[index + 1];
        result.columns[index] = transform.ss * s + transform.st * t;
        result.columns[index + 1] = transform.ts * s + transform.tt * t;
    }
    result.columns[12] += transform.s;
    result.columns[13] += transform.t;
    return result;
}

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
    const auto includeTexture = [&](const VehicleLayer& layer) {
        const unsigned key = TextureKey(layer);
        if (texturesSeen[key]) return;
        texturesSeen.set(key);
        const auto& texture = asset.textures[layer.sampler[0]];
        for (unsigned mip = 0; mip <= texture.mipCount; ++mip)
            count += AlignedTextureBytes(Dimension(std::max(1u, texture.width >> mip), layer.sampler[2]),
                                         Dimension(std::max(1u, texture.height >> mip), layer.sampler[3]),
                                         asset.texturePixelBytes);
    };
    for (const auto& part : std::span(asset.parts).first(asset.partCount)) {
        const auto& layer = BaseLayer(part);
        if (layer.sampler.empty()) return 0;
        includeTexture(layer);
        VehicleDraw::Reflection reflection;
        if (ReadReflection(asset, part, reflection)) includeTexture(part.layers[1]);
    }
    return count;
}

bool PrepareVehicleDraw(const VehicleAssets& asset, std::span<uint8_t> textureStorage, VehicleDraw& draw)
{
    if ((reinterpret_cast<uintptr_t>(textureStorage.data()) & 63u) ||
        draw.vertices.size() != VehicleVertexCount(asset) ||
        draw.maskVertices.size() != draw.vertices.size() ||
        textureStorage.size() != VehicleTextureBytes(asset)) return false;

    auto vertexStorage = draw.vertices;
    auto maskStorage = draw.maskVertices;
    std::array<const uint8_t*, TextureVariants> prepared{};
    const unsigned pixelBytes = asset.texturePixelBytes;
    const auto prepareTexture = [&](const VehicleLayer& layer) {
        auto& pixels = prepared[TextureKey(layer)];
        if (pixels) return pixels;
        const auto& texture = asset.textures[layer.sampler[0]];
        pixels = textureStorage.data();
        for (unsigned mip = 0; mip <= texture.mipCount; ++mip) {
            const unsigned sourceWidth = std::max(1u, texture.width >> mip);
            const unsigned sourceHeight = std::max(1u, texture.height >> mip);
            const unsigned levelWidth = Dimension(sourceWidth, layer.sampler[2]);
            const unsigned levelHeight = Dimension(sourceHeight, layer.sampler[3]);
            const auto source = mip ? texture.mipPixels[mip - 1] : texture.pixels;
            const unsigned sourceRowBytes = sourceWidth * pixelBytes;
            for (unsigned y = 0; y < levelHeight; ++y) {
                const unsigned row = y < sourceHeight ? y : levelHeight - 1 - y;
                auto* output = textureStorage.data() + y * levelWidth * pixelBytes;
                std::memcpy(output, source.data() + row * sourceRowBytes, sourceRowBytes);
                for (unsigned x = sourceWidth; x < levelWidth; ++x)
                    std::memcpy(output + x * pixelBytes, output + (levelWidth - 1 - x) * pixelBytes, pixelBytes);
            }
            const size_t bytes = AlignedTextureBytes(levelWidth, levelHeight, pixelBytes);
            sceKernelDcacheWritebackRange(textureStorage.data(), bytes);
            textureStorage = textureStorage.subspan(bytes);
        }
        return pixels;
    };
    draw.count = asset.partCount;
    for (unsigned i = 0; i < asset.partCount; ++i) {
        const auto& part = asset.parts[i];
        const auto& layer = BaseLayer(part);
        if (layer.sampler.empty()) return false;
        const auto& texture = asset.textures[layer.sampler[0]];
        const unsigned wrapU = layer.sampler[2], wrapV = layer.sampler[3];
        const unsigned width = Dimension(texture.width, wrapU), height = Dimension(texture.height, wrapV);
        if (width > 512 || height > 512) return false;
        const auto* pixels = prepareTexture(layer);
        auto& reflection = draw.reflections[i];
        reflection = {};
        if (ReadReflection(asset, part, reflection)) {
            const auto& layer = part.layers[1];
            reflection.pixels = prepareTexture(layer);
            if (layer.trilinear) reflection.mipCount = asset.textures[layer.sampler[0]].mipCount;
        }

        const unsigned count = part.triangles * 3u;
        const unsigned format = pixelBytes == 4 ? GU_PSM_8888 : (texture.alpha ? GU_PSM_4444 : GU_PSM_5650);
        const bool normalCoordinates = layer.sampler[1] == 1;
        const float uScale = wrapU == 2 ? .5f : 1.0f, vScale = wrapV == 2 ? .5f : 1.0f;
        VehicleTexTransform environment;
        if (normalCoordinates && layer.matrixMode == 0 && !ReadEnvironmentTransform(layer, environment))
            return false;
        const int projectedAlpha = ProjectedVehicleAlpha(part);
        draw.parts[i] = {pixels, width, height, format, count, wrapU, wrapV,
                         part.cull, layer.trilinear ? texture.mipCount : 0u, normalCoordinates, bool(part.blend),
                         !part.raster.empty(), projectedAlpha >= 0, environment};

        unsigned alpha = projectedAlpha >= 0 ? unsigned(projectedAlpha) : 255u;
        if (part.blend && reflection.pixels &&
            reflection.material.finalAlphaSource == VehicleFinalAlpha::Constant)
            alpha = reflection.material.finalAlpha;
        TrophyReader indices(part.indices), normals(part.normals), uv(layer.uv), raster(part.raster);
        for (unsigned corner = 0; corner < count; ++corner) {
            auto& vertex = vertexStorage[corner];
            const auto rgb = part.raster.empty() ? 0xffffffu : raster.U32() & 0xffffffu;
            const unsigned position = indices.U16() * 12u;
            TrophyReader xyz(part.positions.subspan(position, 12));
            vertex = {normalCoordinates ? 0.0f : std::bit_cast<float>(uv.U32()) * uScale,
                      normalCoordinates ? 0.0f : std::bit_cast<float>(uv.U32()) * vScale,
                      rgb | alpha << 24,
                      std::bit_cast<float>(normals.U32()), std::bit_cast<float>(normals.U32()),
                      std::bit_cast<float>(normals.U32()), std::bit_cast<float>(xyz.U32()),
                      std::bit_cast<float>(xyz.U32()), std::bit_cast<float>(xyz.U32())};
            if (reflection.pixels) {
                maskStorage[corner] = vertex;
                const auto strength = reflection.material.strength;
                const bool usesRaster = strength == VehicleReflectionStrength::Raster ||
                                        strength == VehicleReflectionStrength::RasterDouble;
                maskStorage[corner].rgba = usesRaster ? rgb | 0xff000000u : 0xffffffffu;
            }
        }
        vertexStorage = vertexStorage.subspan(count);
        maskStorage = maskStorage.subspan(count);
    }
    sceKernelDcacheWritebackRange(draw.vertices.data(), draw.vertices.size_bytes());
    sceKernelDcacheWritebackRange(draw.maskVertices.data(), draw.maskVertices.size_bytes());
    return true;
}

namespace {
struct ReflectionSprite {
    int16_t u, v, x, y, z;
};

void CullVehiclePart(unsigned cull)
{
    if (cull && cull < 3) {
        sceGuEnable(GU_CULL_FACE);
        sceGuFrontFace(cull == 2 ? GU_CCW : GU_CW);
    } else {
        sceGuDisable(GU_CULL_FACE);
    }
}

void BindTexture(const uint8_t* pixels, unsigned width, unsigned height, unsigned format,
                 unsigned wrapU, unsigned wrapV, unsigned mipCount = 0)
{
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(format, mipCount, 0, GU_FALSE);
    sceGuTexImage(0, width, height, width, pixels);
    if (mipCount) {
        sceGuTexLevelMode(GU_TEXTURE_AUTO, 0.0f);
        sceGuTexFilter(GU_LINEAR_MIPMAP_LINEAR, GU_LINEAR);
        for (unsigned mip = 1; mip <= mipCount; ++mip) {
            pixels += AlignedTextureBytes(width, height, 4);
            width = std::max(Dimension(1, wrapU), width >> 1);
            height = std::max(Dimension(1, wrapV), height >> 1);
            sceGuTexImage(mip, width, height, width, pixels);
        }
    }
    sceGuTexWrap(wrapU ? GU_REPEAT : GU_CLAMP, wrapV ? GU_REPEAT : GU_CLAMP);
}

void BindEnvironment(const GuMatrix& normalToUv, const VehicleTexTransform& transform)
{
    const auto uvMatrix = ComposeVehicleEnvironment(normalToUv, transform);
    alignas(16) ScePspFMatrix4 matrix;
    static_assert(sizeof(matrix) == sizeof(uvMatrix));
    std::memcpy(&matrix, uvMatrix.columns.data(), sizeof(matrix));
    sceGuSetMatrix(GU_TEXTURE, &matrix);
    sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
    sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
}

void DrawTriangles(std::span<const VehicleGuVertex> vertices)
{
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF |
                                 GU_TRANSFORM_3D, vertices.size(), nullptr, vertices.data());
}

void DrawReflection(const VehicleDraw::Part& part, const VehicleDraw::Reflection& reflection,
                    std::span<const VehicleGuVertex> vertices, const GuMatrix& normalToUv,
                    const VehicleGuTarget& target, unsigned alpha)
{
    constexpr unsigned rgb = 0x00ffffff;
    const auto strength = reflection.material.strength;
    const bool doubleColor = strength == VehicleReflectionStrength::RasterDouble;
    const unsigned scale = (reflection.material.maskScale * alpha + 127u) / 255u;
    if (!scale) return;

    const auto* reflectionSurface = static_cast<const uint8_t*>(sceGeEdramGetAddr()) + target.reflectionOffset;
    for (unsigned y = 0; y < target.height; y += VehicleGuTarget::ReflectionRows) {
        const unsigned rows = std::min(VehicleGuTarget::ReflectionRows, target.height - y);
        auto* quad = static_cast<ReflectionSprite*>(sceGuGetMemory(2 * sizeof(ReflectionSprite)));
        quad[0] = {0, 0, 0, int16_t(y), 0};
        quad[1] = {int16_t(target.width), int16_t(rows), int16_t(target.width), int16_t(y + rows), 0};

        target.BeginScratch(y, rows, false);
        CullVehiclePart(part.cull);

        sceGuColor(0xffffffff);
        if (strength != VehicleReflectionStrength::BaseAlpha) {
            // The scratch vertices supply the authored raster tint, or white
            // when the reflection uses the constant applied below.
            sceGuDisable(GU_TEXTURE_2D);
            sceGuDisable(GU_BLEND);
        } else {
            // White on both inputs to GU_TFX_BLEND isolates base texture alpha.
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0);
            sceGuTexEnvColor(rgb);
            sceGuTexFunc(GU_TFX_BLEND, GU_TCC_RGBA);
            sceGuTexFilter(GU_LINEAR, GU_LINEAR);
            sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
            BindTexture(part.pixels, part.width, part.height, part.format, part.uWrap, part.vWrap, part.mipCount);
        }
        DrawTriangles(vertices);

        sceGuDepthMask(GU_TRUE);
        sceGuDepthFunc(GU_EQUAL);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_OTHER_COLOR, GU_FIX, 0, 0);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        BindTexture(reflection.pixels, reflection.width, reflection.height, GU_PSM_8888,
                    reflection.uWrap, reflection.vWrap, reflection.mipCount);
        BindEnvironment(normalToUv, reflection.environment);
        DrawTriangles(vertices);

        target.BeginMask(y, rows);
        DrawTriangles(vertices);
        target.BeginComposite();
        sceGuDisable(GU_CULL_FACE);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, scale * 0x010101u, rgb);
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        BindTexture(reflectionSurface, target.stride, VehicleGuTarget::ReflectionRows, GU_PSM_8888, 0, 0);
        sceGuTexFlush();
        constexpr unsigned quadType = GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D;
        if (doubleColor) {
            // The scratch sum is nonnegative. Doubling its saturated value
            // gives the same final clamp as the authored TEV scale of two.
            sceGuStencilOp(GU_KEEP, GU_KEEP, GU_KEEP);
            sceGuDrawArray(GU_SPRITES, quadType, 2, nullptr, quad);
            sceGuStencilOp(GU_KEEP, GU_KEEP, GU_INCR);
        }
        sceGuDrawArray(GU_SPRITES, quadType, 2, nullptr, quad);
        target.EndComposite();
    }
}
} // namespace

void DrawVehicle(const VehicleDraw& draw, const GuMatrix& normalToUv, const VehicleGuTarget& target)
{
    auto remaining = draw.vertices;
    auto masks = draw.maskVertices;
    for (unsigned index = 0; index < draw.count; ++index) {
        const auto& part = draw.parts[index];
        const auto& reflection = draw.reflections[index];
        const auto vertices = remaining.first(part.count);
        remaining = remaining.subspan(part.count);
        const auto mask = masks.first(part.count);
        masks = masks.subspan(part.count);
        if (part.cull == 3) continue;
        // Opaque materials use the model stencil for coverage, so the
        // authored base alpha can remain a reflection mask without affecting
        // silhouette compositing. Blended materials need their final TEV alpha.
        const bool hasReflection = reflection.pixels &&
                                   (!part.blend ||
                                    reflection.material.finalAlphaSource == VehicleFinalAlpha::Constant);
        const unsigned alpha = part.blend && hasReflection ? reflection.material.finalAlpha : 255u;
        CullVehiclePart(part.cull);
        if (hasReflection && reflection.material.strength == VehicleReflectionStrength::RasterDouble) {
            // A null base raster produces black. Reserve its coverage and
            // depth before adding the doubled reflection.
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0, 0);
        } else if (part.blend) {
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        } else {
            sceGuDisable(GU_BLEND);
        }
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexFunc(part.raster ? GU_TFX_MODULATE : GU_TFX_REPLACE,
                     hasReflection || part.constantAlpha ? GU_TCC_RGB : GU_TCC_RGBA);
        BindTexture(part.pixels, part.width, part.height, part.format, part.uWrap, part.vWrap, part.mipCount);
        if (part.normalCoordinates) BindEnvironment(normalToUv, part.environment);
        else sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        DrawTriangles(vertices);
        if (hasReflection) DrawReflection(part, reflection, mask, normalToUv, target, alpha);
    }
    sceGuColor(0xffffffff);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_BLEND);
}
} // namespace PspMenuPreview
