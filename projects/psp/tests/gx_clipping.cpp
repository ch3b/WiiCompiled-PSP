#include "psp_gx_target.h"
#include <dolphin/gx/GXStruct.h>
#include <dolphin/gx/GXGeometry.h>
#include <dolphin/gx/GXPixel.h>
#include <dolphin/gx/GXCull.h>
#include <dolphin/gx/GXTransform.h>
#include <dolphin/gx/GXVert.h>
#include <cassert>
#include <array>
#include <bit>
#include <cmath>
#include <vector>

static std::vector<PspGx::Vertex> submitted;
static bool usedTexture;
static PspGx::Primitive lastPrimitive;

bool PspGx::Draw(Primitive primitive, std::span<const Vertex> vertices, bool textured)
{
    lastPrimitive = primitive;
    usedTexture = textured;
    submitted.insert(submitted.end(), vertices.begin(), vertices.end());
    return true;
}

int main()
{
    const float world[] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
    const auto encode = [](auto values) {
        const auto words = std::span(values);
        std::array<uint8_t, 4 * decltype(words)::extent> bytes{};
        for (size_t i = 0; i < words.size(); ++i) {
            const auto value = std::bit_cast<uint32_t>(words[i]);
            for (unsigned byte = 0; byte < 4; ++byte)
                bytes[i * 4 + byte] = static_cast<uint8_t>(value >> (24 - byte * 8));
        }
        return bytes;
    };
    PspGx::WriteXf(0, encode(std::to_array(world)));
    auto projectionWords = encode(std::array{1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f});
    projectionWords.back() = GX_ORTHOGRAPHIC;
    PspGx::WriteXf(0x1020, projectionWords);
    GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(-2, 0, -0.5f); GXColor3u8(255, 0, 0); GXTexCoord2f32(0, 0);
    GXPosition3f32(0, -0.5f, -0.5f); GXColor3u8(0, 255, 0); GXTexCoord2f32(1, 0);
    GXPosition3f32(0, 0.5f, -0.5f); GXColor3u8(0, 0, 255); GXTexCoord2f32(1, 1);
    GXEnd();
    assert(submitted.size() == 6 && usedTexture);
    GXClearVtxDesc();
    unsigned edgeVertices = 0;
    for (const auto& v : submitted) {
        assert(v.x >= -1 && v.x <= 1 && std::isfinite(v.y) && v.z == 0.5f);
        if (v.x == -1) {
            ++edgeVertices;
            assert((v.rgba & 255) == 128 && v.s == 0.5f);
        }
    }
    assert(edgeVertices > 0);
    submitted.clear();

    // An in-bounds quad keeps the same winding and per-corner attributes
    // when its two triangles reuse the shared transforms.
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(-0.5f, -0.5f, -0.5f); GXColor3u8(255, 0, 0);
    GXPosition3f32(0.5f, -0.5f, -0.5f); GXColor3u8(0, 255, 0);
    GXPosition3f32(0.5f, 0.5f, -0.5f); GXColor3u8(0, 0, 255);
    GXPosition3f32(-0.5f, 0.5f, -0.5f); GXColor3u8(255, 255, 255);
    GXEnd();
    assert(submitted.size() == 6 && lastPrimitive == PspGx::Primitive::Triangles);
    assert(submitted[0].x == -0.5f && submitted[1].x == 0.5f);
    assert(submitted[1].y == -0.5f && submitted[2].y == 0.5f);
    assert(submitted[3].x == submitted[0].x && submitted[3].y == submitted[0].y);
    assert(submitted[4].x == submitted[2].x && submitted[4].y == submitted[2].y);
    assert(submitted[3].rgba == submitted[0].rgba && submitted[4].rgba == submitted[2].rgba);
    submitted.clear();

    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(0, 0, -2);
    GXPosition3f32(0, -0.5f, -2);
    GXPosition3f32(0.5f, 0.5f, -2);
    GXEnd();
    assert(submitted.empty());

    // With a perspective projection, one vertex behind the camera must
    // leave the visible part of the triangle intact.
    const float perspective[] = {1,0,0,0, 0,1,0,0, 0,0,0,-0.5f, 0,0,-1,0};
    GXSetProjection(perspective, GX_PERSPECTIVE);
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(0, 0.25f, 1);
    GXPosition3f32(-0.25f, -0.25f, -1);
    GXPosition3f32(0.25f, -0.25f, -1);
    GXEnd();
    assert(submitted.size() == 6);
    for (const auto& v : submitted)
        assert(std::isfinite(v.x) && std::isfinite(v.y) && v.z >= 0 && v.z <= 1);
    submitted.clear();
    GXBegin(GX_LINES, GX_VTXFMT0, 2);
    GXPosition3f32(-2, 0, -1);
    GXPosition3f32(0, 0, -1);
    GXEnd();
    assert(lastPrimitive == PspGx::Primitive::Lines && submitted.size() == 2);
    assert(submitted[0].x == -1 && submitted[1].x == 0);

    submitted.clear();
    GXSetProjection(std::array<float, 16>{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}.data(),
                    GX_ORTHOGRAPHIC);
    const float textureMatrix[] = {2,0,0,0.25f, 0,3,0,0.5f};
    GXLoadTexMtxImm(textureMatrix, GX_TEXMTX0, GX_MTX2x4);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(0.25f, 0, -0.5f);
    GXPosition3f32(0.5f, 0, -0.5f);
    GXPosition3f32(0.25f, 0.5f, -0.5f);
    GXEnd();
    assert(usedTexture && submitted.size() == 3);
    assert(submitted[0].s == 0.75f && submitted[0].t == 0.5f);

    submitted.clear();
    GXSetViewport(0, 0, 640, 480, 0, 1);
    GXSetZScaleOffset(0.75f, 0.5f);
    // Updating only the horizontal XF offset must preserve the programmed depth.
    PspGx::WriteXf(0x101d, encode(std::array{740.0f}));
    GXBegin(GX_POINTS, GX_VTXFMT0, 1);
    GXPosition3f32(0, 0, -0.5f);
    GXEnd();
    assert(submitted.size() == 1);
    assert(std::abs(submitted[0].x - 0.25f) < 0.00001f);
    assert(std::abs(submitted[0].z - 0.5f) < 0.00001f);

    GXSetViewport(0, 0, 640, 480, 0, 1);
    const auto drawCrossingEdge = [] {
        submitted.clear();
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
        GXPosition3f32(-2, 0, -0.5f);
        GXPosition3f32(0, -0.5f, -0.5f);
        GXPosition3f32(0, 0.5f, -0.5f);
        GXEnd();
    };
    GXSetClipMode(GX_CLIP_DISABLE);
    drawCrossingEdge();
    assert(submitted.size() == 3 && submitted[0].x == -2);
    PspGx::WriteXf(0x1005, encode(std::array{uint32_t{0}}));
    drawCrossingEdge();
    assert(submitted.size() == 6);

    const float normalMatrix[] = {0,0,1,0, 0,1,0,0, -1,0,0,0};
    GXLoadNrmMtxImm(normalMatrix, 0);
    std::array<uint32_t, 16> light{};
    light[3] = 0xff8000ff;
    light[10] = std::bit_cast<uint32_t>(1.0f);
    light[12] = std::bit_cast<uint32_t>(-0.5f);
    PspGx::WriteXf(0x600, encode(light));
    PspGx::WriteXf(0x1009, encode(std::array{1u, 0u, 0u, 0xffffffffu}));
    PspGx::WriteXf(0x100e, encode(std::array{2u | 4u | (uint32_t(GX_DF_CLAMP) << 7)}));
    submitted.clear();
    GXBegin(GX_POINTS, GX_VTXFMT0, 1);
    GXPosition3f32(0, 0, -0.5f);
    GXNormal3f32(0, 0, 1);
    GXEnd();
    assert(submitted.size() == 1 && submitted[0].rgba == 0xff0080ff);

    GXSetFog(GX_FOG_LIN, 0, 1, 0, 1, {0, 0, 255, 255});
    submitted.clear();
    GXBegin(GX_POINTS, GX_VTXFMT0, 1);
    GXPosition3f32(0, 0, -0.5f);
    GXNormal3f32(0, 0, 1);
    GXEnd();
    assert(submitted.size() == 1 && submitted[0].rgba == 0xff804080);

    const auto drawDepthTriangle = [](float leftZ, float rightZ) {
        submitted.clear();
        GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
        GXPosition3f32(-0.5f, 0, leftZ);
        GXPosition3f32(0.5f, -0.5f, rightZ);
        GXPosition3f32(0.5f, 0.5f, rightZ);
        GXEnd();
    };
    drawDepthTriangle(-0.75f, -0.25f);
    GXSetCoPlanar(GX_TRUE);
    drawDepthTriangle(-0.5f, -0.5f);
    assert(submitted.size() == 3 && submitted[0].z == 0.25f && submitted[1].z == 0.75f);
    GXSetCoPlanar(GX_FALSE);
}
