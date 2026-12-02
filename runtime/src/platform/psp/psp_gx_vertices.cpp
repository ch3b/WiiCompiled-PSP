#include "psp_gx_target.h"
#include "psp_menu_timing.h"

#include <dolphin/gx/GXStruct.h>
#include <dolphin/gx/GXGeometry.h>
#include <dolphin/gx/GXPixel.h>
#include <dolphin/gx/GXCull.h>
#include <dolphin/gx/GXTransform.h>
#include <dolphin/gx/GXVert.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
struct Position {
    float x, y, z;
    unsigned matrix;
    uint32_t color = 0xffffffffu;
    float s = 0, t = 0;
    unsigned texCoords = 0;
    std::array<float, 3> normal{0, 0, 1};
    unsigned textureMatrix = GX_IDENTITY;
};

std::array<std::array<float, 4>, 64> matrices{}, postMatrices{};
using Vector3 = std::array<float, 3>;
std::array<Vector3, 32> normalMatrices{};
std::array<bool, 32> normalRowsLoaded{};
std::array<std::array<uint32_t, 16>, 8> lightRegisters{};
uint32_t ambientColor, materialColor, colorControl, alphaControl;
unsigned colorChannels;

struct TextureGenerator {
    GXTexGenType kind = GX_TG_MTX2x4;
    GXTexGenSrc source = GX_TG_TEX0;
    unsigned matrix = GX_IDENTITY;
    unsigned postMatrix = GX_PTIDENTITY;
    bool normalize = false;
};
TextureGenerator texgen;
unsigned textureGenerators = 1;
unsigned nextTextureMatrix = GX_IDENTITY;
std::array<float, 16> projection{};
std::array<unsigned, GX_MAX_VTXFMT> positionFraction{};
std::array<std::array<unsigned, 8>, GX_MAX_VTXFMT> textureFraction{};
bool textured = false;
bool triangleClipping = true;
bool depthFrozen = false;
struct DepthPlane {
    float dx, dy, offset;
    bool valid = false;
};
DepthPlane depthPlane{};
struct Fog {
    GXFogType type = GX_FOG_NONE;
    float start = 0, end = 0;
    GXColor color{};
};
Fog fog;
GXPrimitive primitive;
GXVtxFmt format;
unsigned expected, currentMatrix, nextMatrix;
std::array<GXAttrType, GX_VA_MAX_ATTR> descriptors{};
std::array<float, 6> viewport{0, 0, 640, 480, 0, 1};
constexpr float xfDepthRange = 16777216.0f;
std::array<float, 6> rawViewport{320, -240, xfDepthRange, 660, 580, xfDepthRange};
std::vector<Position> positions;
std::vector<PspGx::Vertex> drawVertices;

void Position3(float x, float y, float z)
{
    if (positions.size() >= expected)
        throw std::runtime_error("PSP GX position exceeds the active primitive");
    positions.push_back({x, y, z, descriptors[GX_VA_PNMTXIDX] != GX_NONE ? nextMatrix : currentMatrix});
    positions.back().textureMatrix =
        descriptors[GX_VA_TEX0MTXIDX] != GX_NONE ? nextTextureMatrix : texgen.matrix;
}

void FixedPosition(float x, float y, float z)
{
    const float scale = std::ldexp(1.0f, -static_cast<int>(positionFraction[format]));
    Position3(x * scale, y * scale, z * scale);
}

struct ClipVertex {
    float x, y, z, w;
    std::array<float, 4> color;
    float s, t;
    float eyeDepth;
};

std::array<float, 2> GenerateTextureCoordinates(const Position& v)
{
    std::array<float, 3> coordinates{v.s, v.t, 1};
    if (texgen.source == GX_TG_POS) coordinates = {v.x, v.y, v.z};
    if (texgen.source == GX_TG_NRM) coordinates = v.normal;
    const auto transform = [](const auto& storage, unsigned index,
                              const std::array<float, 3>& source, unsigned rows) {
        std::array<float, 3> result{0, 0, 1};
        if (index + rows > storage.size()) return source;
        for (unsigned i = 0; i < rows; ++i) {
            const auto& row = storage[index + i];
            result[i] = row[0]*source[0] + row[1]*source[1] + row[2]*source[2] + row[3];
        }
        return result;
    };
    if (v.textureMatrix < GX_IDENTITY)
        coordinates = transform(matrices, v.textureMatrix, coordinates,
                                texgen.kind == GX_TG_MTX3x4 ? 3 : 2);
    if (texgen.normalize) {
        const auto [x, y, z] = coordinates;
        const float length = std::sqrt(x*x + y*y + z*z);
        if (length > 0)
            for (auto& value : coordinates) value /= length;
    }
    if (texgen.postMatrix >= 64 && texgen.postMatrix < GX_PTIDENTITY)
        coordinates = transform(postMatrices, texgen.postMatrix - 64, coordinates, 3);
    const float q = coordinates[2];
    return q != 0 ? std::array{coordinates[0] / q, coordinates[1] / q}
                  : std::array{coordinates[0], coordinates[1]};
}

float Dot(const Vector3& a, const Vector3& b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

Vector3 Normalize(Vector3 value)
{
    const float length = std::sqrt(Dot(value, value));
    if (length > 0)
        for (auto& component : value) component /= length;
    return value;
}

std::array<float, 4> VertexColor(const Position& v, const float* eye)
{
    std::array<float, 4> color{};
    for (unsigned i = 0; i < color.size(); ++i) color[i] = (v.color >> (8*i)) & 255;
    if (!colorChannels) return color;

    const auto activeLights = [](uint32_t control) {
        return (control & 2) ? ((control >> 2) & 15) | ((control >> 7) & 240) : 0;
    };
    const unsigned rgbLights = activeLights(colorControl);
    const unsigned alphaLights = activeLights(alphaControl);
    Vector3 normal{};
    if (rgbLights || alphaLights) {
        normal = v.normal;
        const unsigned matrix = v.matrix & 31;
        if (matrix + 2 < normalMatrices.size() && normalRowsLoaded[matrix] &&
            normalRowsLoaded[matrix + 1] && normalRowsLoaded[matrix + 2]) {
            for (unsigned row = 0; row < 3; ++row)
                normal[row] = Dot(normalMatrices[matrix + row], v.normal);
        }
        normal = Normalize(normal);
    }
    for (unsigned i = 0; i < color.size(); ++i) {
        const uint32_t control = i == 3 ? alphaControl : colorControl;
        const unsigned shift = 24 - 8*i;
        const float material = (control & 1) ? color[i] : (materialColor >> shift) & 255;
        float lightSum = 255;
        if (control & 2) {
            lightSum = (control & 64) ? color[i] : (ambientColor >> shift) & 255;
            const unsigned mask = i == 3 ? alphaLights : rgbLights;
            const unsigned diffuseMode = (control >> 7) & 3;
            for (unsigned light = 0; light < lightRegisters.size(); ++light) {
                if (!(mask & (1u << light))) continue;
                const auto& words = lightRegisters[light];
                const auto scalar = [&](unsigned offset) { return std::bit_cast<float>(words[offset]); };
                const Vector3 delta{scalar(10)-eye[0], scalar(11)-eye[1], scalar(12)-eye[2]};
                const float distance = std::sqrt(Dot(delta, delta));
                const auto direction = distance > 0 ?
                    Vector3{delta[0] / distance, delta[1] / distance, delta[2] / distance} : normal;
                const float facing = Dot(normal, direction);
                const float diffuse = diffuseMode == GX_DF_SIGN ? facing :
                                      diffuseMode == GX_DF_CLAMP ? std::max(0.0f, facing) : 1.0f;
                float attenuation = 1;
                if (control & 512) {
                    const bool spot = (control & 1024) != 0;
                    const Vector3 axis{scalar(13), scalar(14), scalar(15)};
                    const float cosine = spot ? std::max(0.0f, Dot(direction, axis)) :
                        facing >= 0 ? std::max(0.0f, Dot(normal, axis)) : 0.0f;
                    const float numerator = scalar(4) + cosine * (scalar(5) + cosine * scalar(6));
                    const float radius = spot ? distance : cosine;
                    Vector3 factors{scalar(7), scalar(8), scalar(9)};
                    if (!spot && diffuseMode != GX_DF_NONE) factors = Normalize(factors);
                    const float divisor = Dot(factors, {1, radius, radius*radius});
                    attenuation = divisor != 0 ? std::max(0.0f, numerator / divisor) :
                                  numerator > 0 ? 1.0f : 0.0f;
                }
                lightSum += std::round(attenuation * diffuse * ((words[3] >> shift) & 255));
            }
        }
        color[i] = material * std::clamp(lightSum, 0.0f, 255.0f) / 255.0f;
    }
    return color;
}

ClipVertex Transform(const Position& v)
{
    if (v.matrix > matrices.size() - 3)
        throw std::runtime_error("PSP GX position matrix index is outside XF memory");
    float eye[4] = {0, 0, 0, 1};
    for (unsigned i = 0; i < 3; ++i) {
        const auto& row = matrices[v.matrix + i];
        eye[i] = row[0]*v.x + row[1]*v.y + row[2]*v.z + row[3];
    }
    float clip[4]{};
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
            clip[i] += projection[i*4 + j] * eye[j];
    const auto [s, t] = textured ? GenerateTextureCoordinates(v) : std::array{v.s, v.t};
    return {clip[0], clip[1], clip[2], clip[3], VertexColor(v, eye), s, t, -eye[2]};
}

ClipVertex Intersect(const ClipVertex& from, const ClipVertex& to, float d0, float d1)
{
    const float t = d0 / (d0 - d1);
    ClipVertex result{
        std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t),
        std::lerp(from.z, to.z, t), std::lerp(from.w, to.w, t), {},
        std::lerp(from.s, to.s, t), std::lerp(from.t, to.t, t),
        std::lerp(from.eyeDepth, to.eyeDepth, t),
    };
    for (unsigned i = 0; i < 4; ++i)
        result.color[i] = std::lerp(from.color[i], to.color[i], t);
    return result;
}

float FogAmount(float eyeDepth)
{
    if (fog.type == GX_FOG_NONE || fog.end <= fog.start || !std::isfinite(eyeDepth))
        return 0;
    const float depth = std::clamp((eyeDepth - fog.start) / (fog.end - fog.start), 0.0f, 1.0f);
    switch (static_cast<unsigned>(fog.type) & 7) {
    case 2: return depth;
    case 4: return 1.0f - std::exp2(-8.0f * depth);
    case 5: return 1.0f - std::exp2(-8.0f * depth * depth);
    case 6: return std::exp2(-8.0f * (1.0f - depth));
    case 7: return std::exp2(-8.0f * (1.0f - depth) * (1.0f - depth));
    default: return 0;
    }
}

PspGx::Vertex Project(const ClipVertex& clip)
{
    const float reciprocalW = 1.0f / clip.w;
    const float x = viewport[0] + (1.0f + clip.x * reciprocalW) * viewport[2] * 0.5f;
    const float y = viewport[1] + (1.0f - clip.y * reciprocalW) * viewport[3] * 0.5f;
    const float z = viewport[5] + clip.z * reciprocalW * (viewport[5] - viewport[4]);
    uint32_t color = 0;
    const float fogAmount = FogAmount(clip.eyeDepth);
    const float fogColor[] = {float(fog.color.r), float(fog.color.g), float(fog.color.b)};
    for (unsigned i = 0; i < 4; ++i) {
        const float channel = i == 3 ? clip.color[i] : std::lerp(clip.color[i], fogColor[i], fogAmount);
        color |= static_cast<uint32_t>(std::clamp(channel + 0.5f, 0.0f, 255.0f)) << (8 * i);
    }
    return {color, x / 320.0f - 1.0f, 1.0f - y / 240.0f, z, clip.s, clip.t};
}

// GX post-projection depth is [-w, 0]. The positive w plane also
// keeps the perspective divide away from the camera singularity.
using Plane = float (*)(const ClipVertex&);
constexpr Plane planes[] = {
    +[](const ClipVertex& v) { return v.w - 0.00001f; },
    +[](const ClipVertex& v) { return v.w + v.x; },
    +[](const ClipVertex& v) { return v.w - v.x; },
    +[](const ClipVertex& v) { return v.w + v.y; },
    +[](const ClipVertex& v) { return v.w - v.y; },
    +[](const ClipVertex& v) { return v.w + v.z; },
    +[](const ClipVertex& v) { return -v.z; },
};

bool Finite(const ClipVertex& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) &&
           std::isfinite(v.z) && std::isfinite(v.w);
}

bool InsideClipPlanes(const ClipVertex& v)
{
    return v.w - 0.00001f >= 0 && v.w + v.x >= 0 && v.w - v.x >= 0 &&
           v.w + v.y >= 0 && v.w - v.y >= 0 && v.w + v.z >= 0 && -v.z >= 0;
}

void SubmitVertices(PspGx::Primitive mode, bool force = false)
{
    if (drawVertices.empty() || (!force && drawVertices.size() < 3072)) return;
    if (!PspGx::Draw(mode, drawVertices, textured))
        throw std::runtime_error("PSP GX primitive submission failed");
    drawVertices.clear();
}

void Point(unsigned index)
{
    const auto point = Transform(positions[index]);
    if (!Finite(point)) return;
    for (auto distance : planes)
        if (distance(point) < 0) return;
    drawVertices.push_back(Project(point));
    SubmitVertices(PspGx::Primitive::Points);
}

void Line(unsigned a, unsigned b)
{
    auto start = Transform(positions[a]);
    auto end = Transform(positions[b]);
    if (!Finite(start) || !Finite(end)) return;
    for (auto distance : planes) {
        const auto d0 = distance(start), d1 = distance(end);
        if (d0 < 0 && d1 < 0) return;
        if (d0 < 0) start = Intersect(start, end, d0, d1);
        else if (d1 < 0) end = Intersect(start, end, d0, d1);
    }
    drawVertices.push_back(Project(start));
    drawVertices.push_back(Project(end));
    SubmitVertices(PspGx::Primitive::Lines);
}

void SubmitTriangle(PspGx::Vertex a, PspGx::Vertex b, PspGx::Vertex c)
{
    if (depthFrozen) {
        if (depthPlane.valid) {
            for (auto* vertex : {&a, &b, &c})
                vertex->z = depthPlane.offset + depthPlane.dx * vertex->x + depthPlane.dy * vertex->y;
        }
    } else {
        const float abX = b.x - a.x, abY = b.y - a.y;
        const float acX = c.x - a.x, acY = c.y - a.y;
        const float determinant = abX * acY - abY * acX;
        if (std::abs(determinant) > 1e-12f) {
            const float abZ = b.z - a.z, acZ = c.z - a.z;
            const float dx = (abZ * acY - abY * acZ) / determinant;
            const float dy = (abX * acZ - abZ * acX) / determinant;
            depthPlane = {dx, dy, a.z - dx * a.x - dy * a.y, true};
        }
    }
    drawVertices.insert(drawVertices.end(), {a, b, c});
    SubmitVertices(PspGx::Primitive::Triangles);
}

void Triangle(const ClipVertex& firstVertex, const ClipVertex& secondVertex,
              const ClipVertex& thirdVertex)
{
    if (!Finite(firstVertex) || !Finite(secondVertex) || !Finite(thirdVertex)) return;

    // A triangle already inside every plane passes the clipper unchanged.
    // Submit it before allocating and walking the two polygon buffers.
    if (InsideClipPlanes(firstVertex) && InsideClipPlanes(secondVertex) && InsideClipPlanes(thirdVertex)) {
        SubmitTriangle(Project(firstVertex), Project(secondVertex), Project(thirdVertex));
        return;
    }

    // Each half-space can add at most one vertex to a convex polygon.
    constexpr unsigned maxVertices = 3 + 7;
    std::array<ClipVertex, maxVertices> polygon{firstVertex, secondVertex, thirdVertex};
    unsigned count = 3;

    const bool skipClipping = !triangleClipping &&
        std::all_of(polygon.begin(), polygon.begin() + count,
                    [](const auto& v) { return planes[0](v) > 0; });
    if (skipClipping) {
        for (auto distance : planes)
            if (distance(polygon[0]) < 0 && distance(polygon[1]) < 0 &&
                distance(polygon[2]) < 0)
                return;
    }
    const auto clipPlanes = skipClipping ? std::span<const Plane>{} : std::span<const Plane>{planes};
    std::array<ClipVertex, maxVertices> clipped;
    for (auto distance : clipPlanes) {
        unsigned outside = 0;
        for (unsigned i = 0; i < count; ++i)
            outside += distance(polygon[i]) < 0;
        if (outside == 0) continue;
        if (outside == count) return;
        unsigned nextCount = 0;
        const auto* previous = &polygon[count - 1];
        float previousDistance = distance(*previous);
        for (unsigned i = 0; i < count; ++i) {
            const auto& current = polygon[i];
            const float currentDistance = distance(current);
            if ((previousDistance < 0 && currentDistance > 0) ||
                (previousDistance > 0 && currentDistance < 0))
                clipped[nextCount++] = Intersect(*previous, current, previousDistance, currentDistance);
            if (currentDistance >= 0) clipped[nextCount++] = current;
            previous = &current;
            previousDistance = currentDistance;
        }
        count = nextCount;
        if (count < 3) return;
        std::copy_n(clipped.begin(), count, polygon.begin());
    }

    const auto first = Project(polygon[0]);
    auto previous = Project(polygon[1]);
    for (unsigned i = 2; i < count; ++i) {
        const auto current = Project(polygon[i]);
        SubmitTriangle(first, previous, current);
        previous = current;
    }
    SubmitVertices(PspGx::Primitive::Triangles);
}

void Triangle(unsigned a, unsigned b, unsigned c)
{
    const auto first = Transform(positions[a]);
    const auto second = Transform(positions[b]);
    const auto third = Transform(positions[c]);
    Triangle(first, second, third);
}
}

void PspGx::SetChannelColor(unsigned address, unsigned channel, uint32_t value)
{
    auto& color = address == 0x100a ? ambientColor : materialColor;
    const uint32_t mask = channel == GX_COLOR0 ? 0xffffff00u :
                          channel == GX_ALPHA0 ? 0xffu : 0xffffffffu;
    color = (color & ~mask) | (value & mask);
}

void PspGx::WriteXf(unsigned address, std::span<const uint8_t> words)
{
    static std::array<float, 6> rawProjection{};
    static bool orthographic = false;
    bool viewportChanged = false;
    bool projectionChanged = false;
    for (size_t offset = 0; offset + 4 <= words.size(); offset += 4, ++address) {
        const uint32_t value = (uint32_t(words[offset]) << 24) |
                               (uint32_t(words[offset + 1]) << 16) |
                               (uint32_t(words[offset + 2]) << 8) | words[offset + 3];
        const float scalar = std::bit_cast<float>(value);
        if (address < matrices.size() * 4) {
            matrices[address / 4][address % 4] = scalar;
        } else if (address >= 0x400 && address < 0x460) {
            const unsigned index = address - 0x400;
            normalMatrices[index / 3][index % 3] = scalar;
            normalRowsLoaded[index / 3] = true;
        } else if (address >= 0x600 && address < 0x680) {
            const unsigned index = address - 0x600;
            lightRegisters[index / 16][index % 16] = value;
        } else if (address == 0x1009) {
            colorChannels = value & 3;
        } else if (address == 0x100a) {
            ambientColor = value;
        } else if (address == 0x100c) {
            materialColor = value;
        } else if (address == 0x100e) {
            colorControl = value;
        } else if (address == 0x1010) {
            alphaControl = value;
        } else if (address >= 0x500 && address < 0x500 + postMatrices.size() * 4) {
            const unsigned offset = address - 0x500;
            postMatrices[offset / 4][offset % 4] = scalar;
        } else if (address == 0x1005) {
            GXSetClipMode((value & 1u) ? GX_CLIP_DISABLE : GX_CLIP_ENABLE);
        } else if (address == 0x1018) {
            currentMatrix = value & 63;
            texgen.matrix = (value >> 6) & 63;
        } else if (address >= 0x101a && address <= 0x101f) {
            rawViewport[address - 0x101a] = scalar;
            viewportChanged = true;
        } else if (address >= 0x1020 && address <= 0x1026) {
            if (address == 0x1026) orthographic = value == GX_ORTHOGRAPHIC;
            else rawProjection[address - 0x1020] = scalar;
            projectionChanged = true;
        }
    }
    if (viewportChanged) {
        const auto [sx, sy, sz, ox, oy, oz] = rawViewport;
        viewport = {ox - 340 - sx, oy - 340 + sy, sx * 2, -sy * 2,
                    (oz - sz) / xfDepthRange, oz / xfDepthRange};
    }
    if (projectionChanged) {
        const auto [sx, tx, sy, ty, sz, tz] = rawProjection;
        projection = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, sz, tz, 0, 0, 0, 0};
        projection[orthographic ? 3 : 2] = tx;
        projection[orthographic ? 7 : 6] = ty;
        projection[orthographic ? 15 : 14] = orthographic ? 1 : -1;
    }
}

extern "C" void GXSetFog(GXFogType type, f32 start, f32 end, f32, f32, GXColor color)
{
    fog = std::isfinite(start) && std::isfinite(end) ? Fog{type, start, end, color} : Fog{};
}

extern "C" void GXSetCoPlanar(GXBool enable)
{
    depthFrozen = enable != GX_FALSE;
}

extern "C" void GXSetClipMode(GXClipMode mode)
{
    triangleClipping = mode != GX_CLIP_DISABLE;
}

extern "C" void GXSetProjection(const void* matrix, GXProjectionType)
{
    std::memcpy(projection.data(), matrix, sizeof(projection));
}

extern "C" void GXLoadPosMtxImm(const void* matrix, u32 id)
{
    if (id > matrices.size() - 3)
        throw std::runtime_error("PSP GX position matrix upload exceeds XF memory");
    const auto* bytes = static_cast<const uint8_t*>(matrix);
    for (unsigned row = 0; row < 3; ++row)
        std::memcpy(matrices[id + row].data(), bytes + row * 4 * sizeof(float), 4 * sizeof(float));
}

extern "C" void GXLoadNrmMtxImm(const void* matrix, u32 id)
{
    if (id > normalMatrices.size() - 3)
        throw std::runtime_error("PSP GX normal matrix upload exceeds XF memory");
    const auto* bytes = static_cast<const uint8_t*>(matrix);
    for (unsigned row = 0; row < 3; ++row) {
        std::memcpy(normalMatrices[id + row].data(), bytes + row * 4 * sizeof(float), 3 * sizeof(float));
        normalRowsLoaded[id + row] = true;
    }
}

extern "C" void GXSetCurrentMtx(u32 id) { currentMatrix = id; }

extern "C" void GXSetVtxAttrFmt(GXVtxFmt fmt, GXAttr attr, GXCompCnt, GXCompType, u8 frac)
{
    if (fmt >= GX_MAX_VTXFMT) return;
    if (attr == GX_VA_POS) positionFraction[fmt] = frac;
    if (attr >= GX_VA_TEX0 && attr <= GX_VA_TEX7) textureFraction[fmt][attr - GX_VA_TEX0] = frac;
}

extern "C" void GXSetVtxDesc(GXAttr attr, GXAttrType type)
{
    if (static_cast<unsigned>(attr) < descriptors.size()) descriptors[attr] = type;
}

extern "C" void GXClearVtxDesc() { descriptors.fill(GX_NONE); }

extern "C" void GXGetVtxDesc(GXAttr attr, GXAttrType* type)
{
    *type = static_cast<unsigned>(attr) < descriptors.size() ? descriptors[attr] : GX_NONE;
}

extern "C" void GXSetViewport(f32 x, f32 y, f32 w, f32 h, f32 nearZ, f32 farZ)
{
    viewport = {x, y, w, h, nearZ, farZ};
    rawViewport = {w * 0.5f, -h * 0.5f, (farZ - nearZ) * xfDepthRange,
                   x + 340 + w * 0.5f, y + 340 + h * 0.5f, farZ * xfDepthRange};
}

extern "C" void GXSetZScaleOffset(f32 scale, f32 offset)
{
    constexpr float z24Maximum = 16777215.0f;
    rawViewport[2] = z24Maximum * offset;
    rawViewport[5] = 1.0f + z24Maximum * scale;
    viewport[4] = (rawViewport[5] - rawViewport[2]) / xfDepthRange;
    viewport[5] = rawViewport[5] / xfDepthRange;
}

extern "C" void GXSetViewportJitter(f32 x, f32 y, f32 w, f32 h, f32 nearZ, f32 farZ, u32 field)
{
    GXSetViewport(x, field ? y : y - 0.5f, w, h, nearZ, farZ);
}

extern "C" void GXBegin(GXPrimitive type, GXVtxFmt fmt, u16 count)
{
    if (fmt >= GX_MAX_VTXFMT)
        throw std::runtime_error("Invalid PSP GX vertex format");
    if (expected) GXEnd();
    primitive = type;
    format = fmt;
    expected = count;
    nextMatrix = currentMatrix;
    nextTextureMatrix = texgen.matrix;
    positions.clear();
    textured = false;
}

extern "C" void GXMatrixIndex1u8(GXAttr attr, u8 index)
{
    if (attr == GX_VA_PNMTXIDX) nextMatrix = index;
    if (attr == GX_VA_TEX0MTXIDX) nextTextureMatrix = index;
}

extern "C" void GXPosition3f32(f32 x, f32 y, f32 z) { Position3(x, y, z); }
extern "C" void GXPosition2f32(f32 x, f32 y) { Position3(x, y, 0); }
#define PSP_FIXED_POS(suffix, type) \
extern "C" void GXPosition3##suffix(type x, type y, type z) { FixedPosition(x, y, z); } \
extern "C" void GXPosition2##suffix(type x, type y) { FixedPosition(x, y, 0); }
PSP_FIXED_POS(u16, u16)
PSP_FIXED_POS(s16, s16)
PSP_FIXED_POS(u8, u8)
PSP_FIXED_POS(s8, s8)
#undef PSP_FIXED_POS

extern "C" void GXColor4u8(u8 r, u8 g, u8 b, u8 a)
{
    if (!positions.empty())
        positions.back().color = uint32_t(r) | (uint32_t(g) << 8) |
                                 (uint32_t(b) << 16) | (uint32_t(a) << 24);
}
extern "C" void GXColor3u8(u8 r, u8 g, u8 b) { GXColor4u8(r, g, b, 255); }

extern "C" void GXLoadTexMtxImm(const void* matrix, u32 id, GXTexMtxType kind)
{
    const auto* bytes = static_cast<const uint8_t*>(matrix);
    auto& storage = id >= 64 ? postMatrices : matrices;
    const unsigned start = id >= 64 ? id - 64 : id;
    const unsigned rows = kind == GX_MTX2x4 ? 2 : 3;
    if (start + rows > storage.size())
        throw std::runtime_error("PSP GX texture matrix upload exceeds XF memory");
    for (unsigned i = 0; i < rows; ++i)
        std::memcpy(storage[start + i].data(), bytes + i * 4 * sizeof(float), 4 * sizeof(float));
}

extern "C" void GXSetTexCoordGen2(GXTexCoordID coord, GXTexGenType kind, GXTexGenSrc source,
                                  u32 matrix, GXBool normalize, u32 postMatrix)
{
    if (coord == GX_TEXCOORD0) texgen = {kind, source, matrix, postMatrix, normalize != 0};
}

extern "C" void GXSetNumTexGens(u8 count) { textureGenerators = count; }

extern "C" void GXNormal3f32(f32 x, f32 y, f32 z)
{
    if (!positions.empty()) positions.back().normal = {x, y, z};
}

extern "C" void GXNormal3s8(s8 x, s8 y, s8 z) { GXNormal3f32(x / 64.f, y / 64.f, z / 64.f); }
extern "C" void GXNormal3u8(u8 x, u8 y, u8 z) { GXNormal3f32(x / 128.f, y / 128.f, z / 128.f); }
extern "C" void GXNormal3s16(s16 x, s16 y, s16 z) { GXNormal3f32(x / 16384.f, y / 16384.f, z / 16384.f); }
extern "C" void GXNormal3u16(u16 x, u16 y, u16 z) { GXNormal3f32(x / 32768.f, y / 32768.f, z / 32768.f); }

extern "C" void GXTexCoord2f32(f32 s, f32 t)
{
    if (positions.empty()) return;
    auto& vertex = positions.back();
    unsigned selected = 0;
    if (texgen.source >= GX_TG_TEX0 && texgen.source <= GX_TG_TEX7) {
        selected = texgen.source - GX_TG_TEX0;
        if (descriptors[GX_VA_TEX0 + selected] == GX_NONE) return;
    }
    unsigned emitted = 0;
    for (unsigned i = 0; i < selected; ++i)
        emitted += descriptors[GX_VA_TEX0 + i] != GX_NONE;
    if (vertex.texCoords++ != emitted) return;
    vertex.s = s;
    vertex.t = t;
    textured = true;
}

extern "C" void GXTexCoord1f32(f32 s) { GXTexCoord2f32(s, 0); }
static unsigned TextureCoordinateSlot()
{
    unsigned pending = positions.empty() ? 0 : positions.back().texCoords;
    for (unsigned i = 0; i < 8; ++i)
        if (descriptors[GX_VA_TEX0 + i] != GX_NONE && pending-- == 0) return i;
    return 0;
}
#define PSP_FIXED_TEX(suffix, type) \
extern "C" void GXTexCoord2##suffix(type s, type t) { \
    const float scale = std::ldexp(1.0f, -static_cast<int>(textureFraction[format][TextureCoordinateSlot()])); \
    GXTexCoord2f32(s * scale, t * scale); \
} \
extern "C" void GXTexCoord1##suffix(type s) { GXTexCoord2##suffix(s, 0); }
PSP_FIXED_TEX(u16, u16)
PSP_FIXED_TEX(s16, s16)
PSP_FIXED_TEX(u8, u8)
PSP_FIXED_TEX(s8, s8)
#undef PSP_FIXED_TEX

extern "C" void GXEnd()
{
    if (!expected) return;
    if (positions.size() != expected)
        throw std::runtime_error("Incomplete PSP GX primitive");
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    if (PspGx::SkipQaMenuFrame()) {
        expected = 0;
        return;
    }
#endif
    PSP_TIME_SCOPE(gxEnd);
    textured = textureGenerators != 0 && (textured || texgen.source == GX_TG_POS || texgen.source == GX_TG_NRM);
    drawVertices.clear();
    auto outputPrimitive = PspGx::Primitive::Triangles;
    switch (primitive) {
    case GX_QUADS:
        for (unsigned i = 0; i + 3 < expected; i += 4) {
            const auto first = Transform(positions[i]);
            const auto second = Transform(positions[i + 1]);
            const auto third = Transform(positions[i + 2]);
            const auto fourth = Transform(positions[i + 3]);
            if (Finite(first) && Finite(second) && Finite(third) && Finite(fourth) &&
                InsideClipPlanes(first) && InsideClipPlanes(second) &&
                InsideClipPlanes(third) && InsideClipPlanes(fourth)) {
                const auto a = Project(first);
                const auto c = Project(third);
                SubmitTriangle(a, Project(second), c);
                SubmitTriangle(a, c, Project(fourth));
            } else {
                Triangle(first, second, third);
                Triangle(first, third, fourth);
            }
        }
        break;
    case GX_TRIANGLES:
        for (unsigned i = 0; i + 2 < expected; i += 3) Triangle(i, i + 1, i + 2);
        break;
    case GX_TRIANGLESTRIP:
        for (unsigned i = 2; i < expected; ++i) Triangle(i - 2 + (i & 1), i - 1 - (i & 1), i);
        break;
    case GX_TRIANGLEFAN:
        for (unsigned i = 2; i < expected; ++i) Triangle(0, i - 1, i);
        break;
    case GX_POINTS:
        outputPrimitive = PspGx::Primitive::Points;
        for (unsigned i = 0; i < expected; ++i) Point(i);
        break;
    case GX_LINES:
        outputPrimitive = PspGx::Primitive::Lines;
        for (unsigned i = 1; i < expected; i += 2) Line(i - 1, i);
        break;
    case GX_LINESTRIP:
        outputPrimitive = PspGx::Primitive::Lines;
        for (unsigned i = 1; i < expected; ++i) Line(i - 1, i);
        break;
    default:
        throw std::runtime_error("Unsupported PSP GX primitive");
    }
    SubmitVertices(outputPrimitive, true);
    expected = 0;
}
