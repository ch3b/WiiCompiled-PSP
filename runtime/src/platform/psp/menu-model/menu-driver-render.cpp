#include "menu-driver-render.h"
#include "menu-driver-lights.h"
#include "menu-vehicle-gu.h"

#include <algorithm>

#include <cstdio>

#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>

namespace PspMenuPreview {
bool DriverLightMaps::Read(std::span<const uint8_t> bytes)
{
    if (bytes.size() != 8 + 2 * Image{}.size() || std::memcmp(bytes.data(), "WCMLITE1", 8))
        return false;
    std::memcpy(diffuse.data(), bytes.data() + 8, diffuse.size());
    std::memcpy(highlight.data(), bytes.data() + 8 + diffuse.size(), highlight.size());
    return true;
}

const DriverLightMaps* DriverLightMaps::PreRace()
{
    static DriverLightMaps maps;
    static const bool loaded = [] {
        std::array<uint8_t, 9 + 2 * DriverLightMaps::Image{}.size()> bytes;
        auto* file = std::fopen("driver-lights.view", "rb");
        if (!file) return false;
        const auto length = std::fread(bytes.data(), 1, bytes.size(), file);
        std::fclose(file);
        if (!maps.Read(std::span(bytes).first(length))) return false;
        sceKernelDcacheWritebackRange(&maps, sizeof(maps));
        return true;
    }();
    return loaded ? &maps : nullptr;
}

namespace {
float Float(std::span<const uint8_t> bytes)
{
    float value;
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}

struct DriverLightRecipe {
    bool diffuse, highlight;
};

bool DriverRecipe(const DriverPart& part, DriverLightRecipe& recipe)
{
    if (part.blend || part.material.size() != DriverRasterBytes || part.tev.size() != 75 ||
        part.rasterColors.size() != part.corners * 4u)
        return false;
    const auto stage0 = part.tev.first(25), stage1 = part.tev.subspan(25, 25), stage2 = part.tev.last(25);
    auto matches = [](auto bytes, const auto& values) {
        return bytes.size() == values.size() &&
               !std::memcmp(bytes.data(), values.data(), values.size());
    };
    const auto flags = [](unsigned control) { return control == 0x703 || control == 0x701; };
    if (!flags(Word(part.material.subspan(4))) || !flags(Word(part.material.subspan(8))) ||
        !matches(part.material.subspan(12, 8), std::to_array<uint8_t>({255,255,255,255,255,255,255,255})) ||
        !matches(part.material.subspan(28, 6), std::array<uint8_t, 6>{}) ||
        !matches(stage0.first(5), std::to_array<uint8_t>({1,1,0,12,15})) ||
        !matches(stage0.subspan(6), std::to_array<uint8_t>({11,10,0,0,1,0,0,28,7,7,7,7,0,0,1,0,0,0,0})) ||
        !matches(stage1, std::to_array<uint8_t>({0,0,0,12,15,8,0,4,0,0,1,0,0,28,7,4,5,7,0,0,1,0,0,0,0})) ||
        !matches(stage2.first(5), std::to_array<uint8_t>({2,2,0,31,15})) ||
        !matches(stage2.subspan(6, 8), std::to_array<uint8_t>({1,0,0,0,1,0,0,31})) ||
        (stage0[5] != 8 && stage0[5] != 15) || (stage2[5] != 8 && stage2[5] != 15))
        return false;
    recipe = {stage0[5] == 8, stage2[5] == 8};
    return true;
}

constexpr unsigned DriverVertexType =
    GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D;

void DriverTriangles(std::span<const DriverGuVertex> vertices)
{
    sceGuDrawArray(GU_TRIANGLES, DriverVertexType, vertices.size(), nullptr, vertices.data());
}

void DriverLightTexture(const DriverLightMaps::Image& image, const GuMatrix& normalToUv)
{
    alignas(16) ScePspFMatrix4 env;
    static_assert(sizeof(env) == sizeof(normalToUv));
    std::memcpy(&env, normalToUv.columns.data(), sizeof(env));
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexImage(0, DriverLightMaps::Side, DriverLightMaps::Side, DriverLightMaps::Side, image.data());
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuSetMatrix(GU_TEXTURE, &env);
    sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
    sceGuTexProjMapMode(GU_NORMALIZED_NORMAL);
}

unsigned DriverGuFormat(DriverTextureFormat format)
{
    if (format == DriverRgba8888) return GU_PSM_8888;
    return format == DriverRgba4444 ? GU_PSM_4444 : GU_PSM_5650;
}

void DriverBaseTexture(const DriverGuTexture& texture, const DriverTexture& image, const DriverPart& part)
{
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(DriverGuFormat(image.format), 0, 0, GU_FALSE);
    sceGuTexImage(0, texture.width, texture.height, texture.width, texture.pixels);
    sceGuTexWrap(part.wrapU ? GU_REPEAT : GU_CLAMP, part.wrapV ? GU_REPEAT : GU_CLAMP);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
}

struct DriverLightSprite { int16_t u, v, x, y, z; };

void DriverComposite(const VehicleGuTarget& target, unsigned y, unsigned rows,
                     bool additive, std::span<const DriverGuVertex> vertices)
{
    constexpr unsigned rgb = 0x00ffffff;
    target.BeginMask(y, rows);
    DriverTriangles(vertices);
    target.BeginComposite();
    if (additive) sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, rgb, rgb);
    else sceGuBlendFunc(GU_ADD, GU_FIX, GU_OTHER_COLOR, 0, 0);
    const auto* pixels = static_cast<const uint8_t*>(sceGeEdramGetAddr()) + target.reflectionOffset;
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexImage(0, target.stride, VehicleGuTarget::ReflectionRows, target.stride, pixels);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
    sceGuTexFlush();
    auto* quad = static_cast<DriverLightSprite*>(sceGuGetMemory(2 * sizeof(DriverLightSprite)));
    quad[0] = {0, 0, 0, int16_t(y), 0};
    quad[1] = {int16_t(target.width), int16_t(rows), int16_t(target.width), int16_t(y+rows), 0};
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, nullptr, quad);
    target.EndComposite();
}

void DrawDriverLighting(const DriverPart& part, const DriverGuTexture& texture, const DriverTexture& image,
                        std::span<const DriverGuVertex> vertices, std::span<const DriverGuVertex> masks,
                        const DriverLightRecipe& recipe, const DriverLightMaps& lights, const VehicleGuTarget& target,
                        const GuMatrix& normalToUv)
{
    // GX: C0 = saturate(vertexRGB + lm_0 * vertexA), C1 = baseRGB * C0,
    // C2 = C1 + lm_1 * baseA * vertexA. Rasterize the original pose at each stage.
    constexpr unsigned rgb = 0x00ffffff;
    for (unsigned y = 0; y < target.height; y += VehicleGuTarget::ReflectionRows) {
        const unsigned rows = std::min(VehicleGuTarget::ReflectionRows, target.height - y);
        target.BeginScratch(y, rows, false);
        sceGuDisable(GU_TEXTURE_2D);
        DriverTriangles(vertices);
        sceGuDepthMask(GU_TRUE);
        sceGuDepthFunc(GU_EQUAL);
        sceGuEnable(GU_BLEND);
        if (recipe.diffuse) {
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, rgb);
            sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
            DriverLightTexture(lights.diffuse, normalToUv);
            DriverTriangles(vertices);
        }
        // The base texture has already been sampled into the model surface.
        // Apply C0 there so the original diffuse texel is only sampled once.
        DriverComposite(target, y, rows, false, vertices);

        if (recipe.highlight) {
            target.BeginScratch(y, rows, false);
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0);
            sceGuTexEnvColor(rgb);
            sceGuTexFunc(GU_TFX_BLEND, GU_TCC_RGBA);
            DriverBaseTexture(texture, image, part);
            DriverTriangles(masks);
            sceGuDepthMask(GU_TRUE);
            sceGuDepthFunc(GU_EQUAL);
            sceGuBlendFunc(GU_ADD, GU_OTHER_COLOR, GU_FIX, 0, 0);
            sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
            DriverLightTexture(lights.highlight, normalToUv);
            DriverTriangles(vertices);
            DriverComposite(target, y, rows, true, vertices);
        }
    }
}

} // namespace

// GE does not expose GX's mirror-repeat mode. Duplicate that dimension with
// reversed pixels and halve its UVs when binding the resulting repeat texture.
bool PrepareDriverTextures(const DriverBuffers& model, std::span<uint8_t> storage,
                           DriverGuDraw& draw)
{
    if ((reinterpret_cast<uintptr_t>(storage.data()) & 63u) ||
        draw.vertices.size() < model.corners || draw.maskVertices.size() < model.corners ||
        draw.points.size() < model.maxVertices)
        return false;

    for (unsigned i = 0; i < model.partCount; ++i) {
        const auto& part = model.parts[i];
        const auto& image = model.textures[part.texture];
        const unsigned width = image.width * (part.wrapU == 2 ? 2 : 1);
        const unsigned height = image.height * (part.wrapV == 2 ? 2 : 1);
        if (width > 512 || height > 512) return false;
        const unsigned pixelBytes = image.PixelBytes();
        const size_t bytes = (width * height * pixelBytes + 63u) & ~size_t(63);
        if (bytes > storage.size()) return false;

        for (unsigned y = 0; y < height; ++y) {
            const unsigned row = y < image.height ? y : height - 1 - y;
            auto* output = storage.data() + y * width * pixelBytes;
            const unsigned rowBytes = image.width * pixelBytes;
            std::memcpy(output, image.pixels.data() + row * rowBytes, rowBytes);
            for (unsigned x = image.width; x < width; ++x)
                std::memcpy(output + x * pixelBytes, output + (width - 1 - x) * pixelBytes, pixelBytes);
        }
        draw.textures[i] = {storage.data(), width, height};
        sceKernelDcacheWritebackRange(storage.data(), bytes);
        storage = storage.subspan(bytes);
    }
    return true;
}

bool DrawDriverBase(const DriverBuffers& model, DriverGuDraw& draw, unsigned clip, unsigned frame,
                    const DriverLightMaps* lights, const VehicleGuTarget* target, const GuMatrix* normalToUv)
{
    if (clip >= model.skin.clips.size() || frame >= model.skin.clips[clip].frames) return false;
    auto vertices = draw.vertices;
    auto masks = draw.maskVertices;
    for (unsigned index = 0; index < model.partCount; ++index) {
        const auto& part = model.parts[index];
        const auto& texture = draw.textures[index];
        const auto& image = model.textures[part.texture];
        auto weights = part.weights;
        DriverLightRecipe recipe{};
        const bool lit = lights && target && normalToUv && DriverRecipe(part, recipe);
        const bool authoredNormal = lit && (recipe.diffuse || recipe.highlight);
        for (unsigned i = 0; i < part.vertices; ++i) {
            const auto xyz = part.positions.subspan(i * 12, 12);
            const auto point = std::array{Float(xyz), Float(xyz.subspan(4)), Float(xyz.subspan(8))};
            const unsigned bytes = 5 * weights[0];
            auto& posed = draw.points[i];
            posed.position = SkinPoint(model.skin, clip, frame, point, weights.subspan(1, bytes),
                                       authoredNormal ? &posed.normal : nullptr);
            weights = weights.subspan(1 + bytes);
        }

        const float scaleU = part.wrapU == 2 ? .5f : 1.0f;
        const float scaleV = part.wrapV == 2 ? .5f : 1.0f;
        for (unsigned i = 0; i < part.corners; ++i) {
            const auto& posed = draw.points[Short(part.indices.subspan(2 * i))];
            const auto [x, y, z] = posed.position;
            const auto uv = part.uv.subspan(8 * i, 8);
            std::array<float, 3> normal{};
            if (authoredNormal) {
                const auto bytes = part.normals.subspan(i * 12, 12);
                const std::array source{Float(bytes), Float(bytes.subspan(4)), Float(bytes.subspan(8))};
                for (unsigned row = 0; row < 3; ++row)
                    for (unsigned column = 0; column < 3; ++column)
                        normal[row] += posed.normal[3 * row + column] * source[column];
            }
            const unsigned rgba = lit ? Word(part.rasterColors.subspan(4 * i, 4)) : 0xffffffffu;
            vertices[i] = {Float(uv) * scaleU, Float(uv.subspan(4)) * scaleV, rgba,
                           normal[0], normal[1], normal[2], x, y, z};
            if (lit && recipe.highlight) {
                masks[i] = vertices[i];
                masks[i].rgba |= 0x00ffffff;
            }
        }
        sceKernelDcacheWritebackRange(vertices.data(), part.corners * sizeof(DriverGuVertex));
        if (lit && recipe.highlight)
            sceKernelDcacheWritebackRange(masks.data(), part.corners * sizeof(DriverGuVertex));
        sceGuDisable(GU_BLEND);
        DriverBaseTexture(texture, image, part);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        DriverTriangles(vertices.first(part.corners));
        if (lit)
            DrawDriverLighting(part, texture, image, vertices.first(part.corners), masks.first(part.corners),
                               recipe, *lights, *target, *normalToUv);
        vertices = vertices.subspan(part.corners);
        masks = masks.subspan(part.corners);
    }
    return true;
}
} // namespace PspMenuPreview
