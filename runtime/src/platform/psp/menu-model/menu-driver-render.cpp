#include "menu-driver-render.h"

#include <pspgu.h>
#include <pspkernel.h>

namespace PspMenuPreview {
namespace {
float Float(std::span<const uint8_t> bytes)
{
    float value;
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}

} // namespace

// GE does not expose GX's mirror-repeat mode. Duplicate that dimension with
// reversed pixels and halve its UVs when binding the resulting repeat texture.
bool PrepareDriverTextures(const DriverBuffers& model, std::span<uint8_t> storage,
                           DriverGuDraw& draw)
{
    if ((reinterpret_cast<uintptr_t>(storage.data()) & 63u) ||
        draw.vertices.size() < model.corners || draw.points.size() < model.maxVertices)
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

bool DrawDriverBase(const DriverBuffers& model, DriverGuDraw& draw, unsigned clip, unsigned frame)
{
    if (clip >= model.skin.clips.size() || frame >= model.skin.clips[clip].frames) return false;
    auto vertices = draw.vertices;
    for (unsigned index = 0; index < model.partCount; ++index) {
        const auto& part = model.parts[index];
        const auto& texture = draw.textures[index];
        const auto& image = model.textures[part.texture];
        auto weights = part.weights;
        for (unsigned i = 0; i < part.vertices; ++i) {
            const auto xyz = part.positions.subspan(i * 12, 12);
            const auto point = std::array{Float(xyz), Float(xyz.subspan(4)), Float(xyz.subspan(8))};
            const unsigned bytes = 5 * weights[0];
            draw.points[i] = SkinPoint(model.skin, clip, frame, point, weights.subspan(1, bytes));
            weights = weights.subspan(1 + bytes);
        }

        const float scaleU = part.wrapU == 2 ? .5f : 1.0f;
        const float scaleV = part.wrapV == 2 ? .5f : 1.0f;
        for (unsigned i = 0; i < part.corners; ++i) {
            const auto [x, y, z] = draw.points[Short(part.indices.subspan(2 * i))];
            const auto uv = part.uv.subspan(8 * i, 8);
            vertices[i] = {Float(uv) * scaleU, Float(uv.subspan(4)) * scaleV, x, y, z};
        }
        sceKernelDcacheWritebackRange(vertices.data(), part.corners * sizeof(DriverGuVertex));
        sceGuEnable(GU_TEXTURE_2D);
        const int format = image.format == DriverRgba8888 ? GU_PSM_8888 :
                           image.format == DriverRgba4444 ? GU_PSM_4444 : GU_PSM_5650;
        sceGuTexMode(format, 0, 0, GU_FALSE);
        sceGuTexImage(0, texture.width, texture.height, texture.width, texture.pixels);
        sceGuTexWrap(part.wrapU ? GU_REPEAT : GU_CLAMP, part.wrapV ? GU_REPEAT : GU_CLAMP);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                       part.corners, nullptr, vertices.data());
        vertices = vertices.subspan(part.corners);
    }
    return true;
}
} // namespace PspMenuPreview
