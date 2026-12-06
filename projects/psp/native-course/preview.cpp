#if MKW_PSP_ITEM_AUDIO
#include "race-item-sound.h"
#if MKW_PSP_MUSHROOM_FX
#include "boost-socket-resource.h"
#include "race-boost-ring.h"
#endif
#endif
#if MKW_PSP_BLOOPER_BATCH
#include "race-blooper-visual.h"
#endif
#if MKW_PSP_OTHER_ITEM_VISUALS
#include "race-item-model-visual.h"
#endif
#if MKW_PSP_PICKUP_FX
#include "race-pickup-visual.h"
#endif
#if MKW_PSP_HIGH_ITEM_BOX
#include "race-item-box-visual.h"
#endif
#if MKW_PSP_BULLET_BATCH
#include "race-bullet-visual.h"
#endif
#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspge.h>
#include <pspgum.h>
#include <pspkernel.h>

#include "course-format.h"
#include "guard-clip.h"
#if MKW_PSP_NATIVE_DRIVE
#include "grand-prix-merit.h"
#endif

#ifndef MKW_PSP_KART_BANK
#define MKW_PSP_KART_BANK 0
#endif
#if MKW_PSP_KART_BANK
#include "course-bank.h"
#include "course-bank-index.h"
#include "opponent-lineup.h"
#endif

#include <algorithm>
#include <cstdarg>
#include <cmath>
#include <cstdint>
#include <bit>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <iterator>
#include <memory>

#ifndef MKW_PSP_NATIVE_DRIVE
#define MKW_PSP_NATIVE_DRIVE 0
#endif

#if MKW_PSP_NATIVE_DRIVE
#include "driving.h"
#include "psp_button_edges.h"
#include "race-log.h"
#if MKW_PSP_QA_DIRECT_COURSE
#include "qa-direct-course.h"
#include <Common.hh>
#include <string_view>
#endif
#if MKW_PSP_RACE_BENCH
#include "race-bench-route.h"
#endif
#if MKW_PSP_KINOKO
#include "kinoko-drive.h"
#include "banana-visual.h"
#include "shell-visual.h"
#if MKW_PSP_COURSE_ACTORS
#include "course-actors.h"
#endif
#include "race-hud-details.h"
#include "race-lakitu.h"
#include "race-wipe.h"
#include "race-leaderboard.h"
#include "race-pause.h"
#endif
#else
PSP_MODULE_INFO(WiiCompiledCourse, PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
#endif

#if MKW_PSP_NATIVE_DRIVE
namespace {
std::FILE* raceLog = nullptr;

struct RaceLogSession {
    ~RaceLogSession()
    {
        if (raceLog) std::fclose(raceLog);
        raceLog = nullptr;
    }
};
}

void RaceLog(const char* format, ...)
{
    if (!raceLog) {
        raceLog = std::fopen("luigi-drive.log", "a");
        if (!raceLog) return;
        std::setvbuf(raceLog, nullptr, _IOLBF, 0);
    }
    va_list arguments;
    va_start(arguments, format);
    const auto result = std::vfprintf(raceLog, format, arguments);
    va_end(arguments);
    if (result < 0) {
        std::fclose(raceLog);
        raceLog = nullptr;
    }
}
#endif

namespace {
constexpr unsigned Width = 480, Height = 272, Stride = 512;
#if MKW_PSP_NATIVE_DRIVE
constexpr unsigned PixelBytes = 2, FrameFormat = GU_PSM_5650;
alignas(64) uint32_t sceneList[32768 + 3 * 16]; // Includes cache-line padding between stages.
#else
constexpr unsigned PixelBytes = 4, FrameFormat = GU_PSM_8888;
#endif
constexpr unsigned FrameBytes = Stride * Height * PixelBytes;
constexpr unsigned DepthBytes = Stride * Height * 2;
constexpr float TanHalfFov = 0.521f; // 55 degree vertical FOV.
constexpr float Aspect = float(Width) / Height;
constexpr unsigned Sky = 1, Cutout = 2, Blend = 4, DoubleRgb = 8;
constexpr unsigned Kart = 16;
constexpr unsigned WheelShift = 5;
constexpr unsigned DriverFrameShift = 8;
constexpr unsigned ItemBox = 1 << 11, ItemQuestion = 1 << 12;
constexpr unsigned ItemFar = 1 << 13;
constexpr unsigned ItemAdditive = 1 << 14, ItemCullFront = 1 << 15;
#if MKW_PSP_KINOKO
// The centered mesh, including its tilted shell and question card, extends
// about 1.52 m below its origin. Keep the pickup sphere at its course position.
constexpr float ItemBoxHoverHeight = 1.6f;
// Keep VFPU-aligned matrices off the PSP thread stack.
alignas(16) ScePspFMatrix4 itemShellMatrices[GrandPrixItems::MaxBoxes];
#endif
constexpr unsigned RoadTexture = 1 << 8;
constexpr unsigned TextureScroll = 1 << 9;
constexpr unsigned TextureSpecular = 1 << 10;
constexpr unsigned MaxScrollFrames = 4096;
struct ScrollOffset { float u, v; };
static_assert(sizeof(ScrollOffset) == 8);
constexpr unsigned MaxBatches = 4096;
alignas(64) uint32_t list[32768];

#if MKW_PSP_KINOKO
struct RaceHud {
    struct Region { uint16_t x, y, w, h; };
    static constexpr unsigned Size = 256;
    static constexpr unsigned BaseRegions = 20, MarioRegions = 21, DriverCount = 24;
    float mapX = 0, mapY = 0, mapScaleX = 0, mapScaleZ = 0;
    static constexpr float MapOriginX = 382, MapOriginY = 92, MapScale = 1.30f;
    Region regions[MarioRegions + DriverCount - 2]{};
    std::array<uint8_t, DriverCount> portraitRegions{};
    unsigned bannerHeight = 128;
    std::array<Region, GrandPrixItems::DoubleMushroomIcon + 1> itemIcons{};
    static constexpr unsigned BannerCount = 5, BannerFrames = 70;
    static constexpr unsigned BaseWidgets = 7, RivalWidgets = 2;
    struct BannerKey { float scale; uint8_t alpha; };
    static_assert(sizeof(BannerKey) == 8);
    Region banners[BannerCount + BaseWidgets + RivalWidgets]{};
    bool rivalWidgets = false;
    RaceHudDetails details;
    BannerKey bannerKeys[BannerFrames]{};
    uint16_t* pixels = nullptr;
    uint16_t* bannerPixels = nullptr;
    uint16_t* rankPixels = nullptr;
    struct MapRacer { ScePspFVector3 position; unsigned driver; };

    bool LoadRanks()
    {
        auto* file = fopen("race-ranks.ui", "rb");
        if (!file) return false;
        constexpr unsigned bytes = 128 * 128 * sizeof(uint16_t);
        rankPixels = static_cast<uint16_t*>(memalign(64, bytes));
        const bool read = rankPixels && fread(rankPixels, bytes, 1, file) == 1 && fgetc(file) == EOF;
        fclose(file);
        if (!read) {
            free(rankPixels);
            rankPixels = nullptr;
            return false;
        }
        sceKernelDcacheWritebackRange(rankPixels, bytes);
        return true;
    }
    bool borrowed = false;

    ~RaceHud()
    {
        free(rankPixels);
        if (!borrowed) {
            free(bannerPixels);
            free(pixels);
        }
    }

    bool Load(const char* path, RaceUiVram* vram = nullptr)
    {
        auto* file = fopen(path, "rb");
        if (!file) return false;
        char version[8];
        const bool versionRead = fread(version, sizeof(version), 1, file) == 1;
        const bool fullItems = versionRead && std::memcmp(version, "WCRACE10", sizeof(version)) == 0;
        const bool oldRoster = versionRead && std::memcmp(version, "WCRACE09", sizeof(version)) == 0;
        rivalWidgets = oldRoster || (versionRead && std::memcmp(version, "WCRACE08", sizeof(version)) == 0);
        bool hasMarioIcon = rivalWidgets ||
            (versionRead && std::memcmp(version, "WCRACE07", sizeof(version)) == 0);
        const auto headerRead = versionRead &&
            (fullItems || hasMarioIcon || std::memcmp(version, "WCRACE06", sizeof(version)) == 0) &&
            fread(&mapX, sizeof(mapX), 1, file) == 1 &&
            fread(&mapY, sizeof(mapY), 1, file) == 1 &&
            fread(&mapScaleX, sizeof(mapScaleX), 1, file) == 1 &&
            fread(&mapScaleZ, sizeof(mapScaleZ), 1, file) == 1;
        if (!headerRead) {
            fclose(file);
            return false;
        }
        if (fullItems) {
            const int flags = fgetc(file);
            if (flags < 0 || flags > 1) {
                fclose(file);
                return false;
            }
            rivalWidgets = hasMarioIcon = flags == 1;
            bannerHeight = Size;
        }
        portraitRegions.fill(16);
        if (hasMarioIcon) portraitRegions[0] = 20;
        unsigned regionCount = hasMarioIcon ? MarioRegions : BaseRegions;
        if (oldRoster || fullItems) {
            const int count = fgetc(file);
            if (count < (oldRoster ? 1 : 0) || count > int(DriverCount - 2) ||
                (count != 0 && !hasMarioIcon)) {
                fclose(file);
                return false;
            }
            for (int i = 0; i < count; ++i) {
                const int driver = fgetc(file);
                if (driver < 0 || driver >= int(DriverCount) || driver == 7 || portraitRegions[driver] != 16) {
                    fclose(file);
                    return false;
                }
                portraitRegions[driver] = regionCount++;
            }
        }
        if (fread(regions, sizeof(Region), regionCount, file) != regionCount) {
            fclose(file);
            return false;
        }
        for (unsigned i = 0; i < regionCount; ++i) {
            const auto& r = regions[i];
            if (!r.w || !r.h || r.x + r.w > Size || r.y + r.h > Size) {
                fclose(file);
                return false;
            }
        }
        constexpr auto bytes = Size * Size * sizeof(uint16_t);
        borrowed = bool(vram);
        pixels = AllocateRaceUiTexture(vram, bytes);
        const auto bannerBytes = Size * bannerHeight * sizeof(uint16_t);
        bannerPixels = AllocateRaceUiTexture(vram, bannerBytes);
        const unsigned bannerRegions = BannerCount + BaseWidgets + (rivalWidgets ? RivalWidgets : 0);
        const auto read = pixels && bannerPixels && ReadRaceUiTexture(file, pixels, bytes, borrowed) &&
            fread(banners, sizeof(Region), bannerRegions, file) == bannerRegions &&
            (!fullItems || fread(itemIcons.data(), sizeof(Region), itemIcons.size(), file) == itemIcons.size()) &&
            fread(bannerKeys, sizeof(bannerKeys), 1, file) == 1 &&
            ReadRaceUiTexture(file, bannerPixels, bannerBytes, borrowed) && details.Load(file, vram);
        fclose(file);
        if (!read) return false;
        for (unsigned i = 0; i < bannerRegions; ++i) {
            const auto& r = banners[i];
            if (!r.w || !r.h || r.x + r.w > Size || r.y + r.h > 128) return false;
        }
        if (fullItems) {
            for (const auto& r : itemIcons)
                if (!r.w || !r.h || r.x + r.w > Size || r.y < 128 || r.y + r.h > bannerHeight)
                    return false;
        }
        for (const auto& key : bannerKeys) {
            if (!std::isfinite(key.scale) || key.scale <= 0 || key.scale > 100) return false;
        }
        if (!borrowed) {
            sceKernelDcacheWritebackRange(pixels, bytes);
            sceKernelDcacheWritebackRange(bannerPixels, bannerBytes);
        }
        return true;
    }

    void DrawMapStart() const
    {
        details.DrawStart(MapOriginX, MapOriginY, MapScale);
    }

    void DrawRivalName(unsigned driver, float x, float y, bool visible)
    {
        details.DrawName(driver, x, y, visible);
    }

    unsigned Portrait(unsigned driver) const
    {
        return driver < portraitRegions.size() ? portraitRegions[driver] : 16;
    }

    void Draw(unsigned milliseconds, unsigned lap, unsigned mushrooms,
              const ScePspFVector3& position, bool results, unsigned driver,
              std::span<const MapRacer> rivals) const
    {
        struct Vertex2D { float u, v, x, y, z; };
        auto* vertices = static_cast<Vertex2D*>(sceGuGetMemory((32 + 2 * rivals.size()) * sizeof(Vertex2D)));
        unsigned count = 0;
        auto sprite = [&](unsigned id, float x, float y, float height) {
            const auto& r = regions[id];
            const float width = height * r.w / r.h;
            vertices[count++] = {float(r.x), float(r.y), x, y, 0};
            vertices[count++] = {float(r.x + r.w), float(r.y + r.h), x + width, y + height, 0};
        };
        const unsigned minutes = std::min(milliseconds / 60000, 9u);
        const unsigned seconds = milliseconds / 1000 % 60, millis = milliseconds % 1000;
        const float timeX = results ? 176.0f : 337.0f;
        const float timeY = results ? 125.0f : 12.0f;
        sprite(13, timeX, timeY + 3, 11);
        sprite(minutes, timeX + 36, timeY, 17);
        sprite(10, timeX + 49, timeY + 2, 11);
        sprite(seconds / 10, timeX + 58, timeY, 17);
        sprite(seconds % 10, timeX + 71, timeY, 17);
        sprite(11, timeX + 85, timeY, 10);
        sprite(millis / 100, timeX + 93, timeY + 3, 13);
        sprite(millis / 10 % 10, timeX + 104, timeY + 3, 13);
        sprite(millis % 10, timeX + 115, timeY + 3, 13);
        if (!results) {
            sprite(14, 400, 36, 11);
            sprite(lap, 431, 33, 16);
            sprite(12, 442, 35, 14);
            sprite(3, 454, 33, 16);

            constexpr float originX = MapOriginX, originY = MapOriginY, scale = MapScale;
            sprite(15, originX, originY, regions[15].h * scale);
            const auto marker = [&](const ScePspFVector3& p, unsigned character) {
                const float u = std::clamp(mapX + p.x * mapScaleX, 0.0f, float(regions[15].w));
                const float v = std::clamp(mapY + p.z * mapScaleZ, 0.0f, float(regions[15].h));
                sprite(Portrait(character), originX + u * scale - 7, originY + v * scale - 7, 14);
            };
            for (const auto& rival : rivals) marker(rival.position, rival.driver);
            marker(position, driver);
            if (mushrooms) sprite(16 + mushrooms, 19, 19, 31);
        }

        sceGuDisable(GU_DEPTH_TEST);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, Size, Size, Size, pixels);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       count, nullptr, vertices);
    }

    void DrawGrandPrix(unsigned item, unsigned place, bool results = false) const
    {
        struct Vertex { float u, v, x, y, z; };
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(6 * sizeof(Vertex)));
        unsigned count = 0;
        const auto sprite = [&](const Region& r, float x, float y, float w, float h) {
            vertices[count++] = {float(r.x), float(r.y), x, y, 0};
            vertices[count++] = {float(r.x + r.w), float(r.y + r.h), x + w, y + h, 0};
        };
        const unsigned placeIcon = rivalWidgets && place == 2 ? BaseWidgets : 0;
        if (rankPixels && place >= 1 && place <= 12) {
            const unsigned slot = place - 1;
            const Region rank{uint16_t(slot % 4 * 32), uint16_t(slot / 4 * 32), 32, 32};
            sprite(rank, results ? 204.5f : 15.0f, results ? 56.0f : 210.0f, 71, 51);
            sceGuTexImage(0, 128, 128, 128, rankPixels);
            sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                           count, nullptr, vertices);
            vertices += count;
            count = 0;
        }
        if (results) {
            if (!rankPixels) sprite(banners[BannerCount + placeIcon], 204.5f, 56, 71, 51);
        } else {
            if (!rankPixels) sprite(banners[BannerCount + placeIcon], 15, 210, 71, 51);
            sprite(banners[BannerCount + 1], 12, 11, 43, 36);
            if (bannerHeight == Size) {
                if (item < itemIcons.size()) sprite(itemIcons[item], 19, 14, 29, 29);
            } else {
                constexpr unsigned ids[] = {0, 1, 2, 3, 18};
                for (unsigned i = 0; i < std::size(ids); ++i)
                    if (ids[i] == item) sprite(banners[BannerCount + i + 2], 19, 14, 29, 29);
                if (rivalWidgets && item == 4)
                    sprite(banners[BannerCount + BaseWidgets + 1], 19, 14, 29, 29);
            }
        }
        if (!count) return;
        sceGuTexImage(0, Size, bannerHeight, Size, bannerPixels);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       count, nullptr, vertices);
    }

    void DrawBanner(RaceBanner banner) const
    {
        if (!banner.id || banner.frame >= BannerFrames) return;
        const auto& key = bannerKeys[banner.frame];
        if (!key.alpha) return;
        const auto& region = banners[banner.id - 1];
        constexpr float FontToScreen = (51.0f / 43) * (272.0f / 480);
        const float scale = FontToScreen * key.scale;
        const float w = region.w * scale, h = region.h * scale;
        const float left = 238.5f - w * .5f, top = 134.3f - h * .5f;
        const float x0 = std::max(left, 0.0f), x1 = std::min(left + w, float(Width));
        const float y0 = std::max(top, 0.0f), y1 = std::min(top + h, float(Height));
        const uint32_t color = (uint32_t(key.alpha) << 24) | 0xffffff;
        struct Vertex { float u, v; uint32_t color; float x, y, z; };
        auto* vertices = static_cast<Vertex*>(sceGuGetMemory(2 * sizeof(Vertex)));
        vertices[0] = {region.x + (x0 - left) / scale, region.y + (y0 - top) / scale, color, x0, y0, 0};
        vertices[1] = {region.x + (x1 - left) / scale, region.y + (y1 - top) / scale, color, x1, y1, 0};
        sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
        sceGuTexImage(0, Size, bannerHeight, Size, bannerPixels);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       2, nullptr, vertices);
    }
};
#endif

using Header = CourseHeader;
using Texture = CourseTexture;
using Batch = CourseBatch;

struct KartVariants {
    const uint8_t* pairs = nullptr;
    const uint8_t* slots = nullptr;
    unsigned count = 0;
};

class CourseBuffer {
public:
    uint8_t* Reserve(size_t bytes)
    {
        if (bytes > capacity) {
            data.reset();
            data.reset(static_cast<uint8_t*>(memalign(64, bytes)));
            capacity = data ? bytes : 0;
        }
        return data.get();
    }

private:
    std::unique_ptr<uint8_t, decltype(&std::free)> data{nullptr, &std::free};
    size_t capacity = 0;
};

struct Camera {
    ScePspFVector3 eye, target;
};

ScePspFVector3 Cross(const ScePspFVector3& a, const ScePspFVector3& b)
{
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}

float Dot(const ScePspFVector3& a, const ScePspFVector3& b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

ScePspFVector3 Normalize(const ScePspFVector3& v)
{
    const float length = std::sqrt(Dot(v, v));
    return {v.x / length, v.y / length, v.z / length};
}

struct Frustum {
    ScePspFVector3 eye, forward, right, up;
    float tanHalfFov;

    bool Includes(const Batch& batch) const
    {
        const ScePspFVector3 delta{
            batch.center[0] - eye.x, batch.center[1] - eye.y, batch.center[2] - eye.z,
        };
        const float radius = batch.radius;
        const float depth = Dot(delta, forward);
        return depth + radius >= 1.0f &&
            std::abs(Dot(delta, up)) <= depth * tanHalfFov + radius * 1.20f &&
            std::abs(Dot(delta, right)) <= depth * tanHalfFov * Aspect + radius * 1.45f;
    }
};

constexpr unsigned VertexType = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D;

using CourseClip::Vertex;
struct SpecularProjection {
    ScePspFVector3 towardLight;
    float shiftU, shiftV;
};
static_assert(sizeof(SpecularProjection) == 20);
constexpr unsigned MaxProjectedVertices = 2048;
alignas(64) Vertex projected[MaxProjectedVertices];

const Vertex* ProjectSpecular(const Vertex* vertices, unsigned count, unsigned& used,
                              const SpecularProjection& material, const ScePspFVector3& forward)
{
    const auto& light = material.towardLight;
    // Mode 4 orients the texture around the camera/light half angle in world
    // space. The source changes its up axis when the half vector is vertical.
    auto half = ScePspFVector3{light.x - forward.x, light.y - forward.y, light.z - forward.z};
    ScePspFVector3 right{}, up{};
    if (Dot(half, half) > 0.f) {
        half = Normalize(half);
        up = {0, 1, 0};
        if (std::abs(half.x) < 1e-6f && std::abs(half.z) < 1e-6f)
            up = {0, 0, half.y > 0 ? 1.f : -1.f};
        right = Normalize(Cross(up, half));
        up = Cross(half, right);
    }
    const auto* normals = reinterpret_cast<const ScePspFVector3*>(vertices + count);
    auto* out = projected + used;
    used += count;
    for (unsigned i = 0; i < count; ++i) {
        out[i] = vertices[i];
        out[i].u = .5f + .5f * Dot(right, normals[i]) + material.shiftU;
        out[i].v = .5f - .5f * Dot(up, normals[i]) + material.shiftV;
    }
    sceKernelDcacheWritebackRange(out, count * sizeof(Vertex));
    return out;
}

#if MKW_PSP_NATIVE_DRIVE
using CourseClip::Plane;
alignas(64) Vertex clipped[32768];
alignas(64) uint16_t visibleIndices[65536];
uint16_t batchMaxIndex[MaxBatches];
uint16_t batchTriangleCount[MaxBatches];
struct WorldBounds {
    float x[2], y[2], z[2];
};
WorldBounds worldBounds[MaxBatches];

struct CullingPlane {
    Plane plane;
    unsigned x, y, z;

    explicit CullingPlane(const ScePspFVector3& normal, const ScePspFVector3& eye, float inset = 0)
        : plane{normal, -Dot(normal, eye) - inset, 0}, x(normal.x >= 0), y(normal.y >= 0),
          z(normal.z >= 0) {}

    bool Excludes(const WorldBounds& bounds) const
    {
        return plane.Evaluate({bounds.x[x], bounds.y[y], bounds.z[z]}) < -0.02f;
    }
};

struct WorldFrustum {
    CullingPlane near, left, right, top, bottom;

    explicit WorldFrustum(const Frustum& view)
        : near(view.forward, view.eye, 1.0f),
          left(Side(view.forward, view.right, view.tanHalfFov * Aspect), view.eye),
          right(Side(view.forward, view.right, -view.tanHalfFov * Aspect), view.eye),
          top(Side(view.forward, view.up, view.tanHalfFov), view.eye),
          bottom(Side(view.forward, view.up, -view.tanHalfFov), view.eye) {}

    bool Includes(const WorldBounds& bounds) const
    {
        return !near.Excludes(bounds) && !left.Excludes(bounds) && !right.Excludes(bounds) &&
            !top.Excludes(bounds) && !bottom.Excludes(bounds);
    }

private:
    static ScePspFVector3 Side(const ScePspFVector3& forward, const ScePspFVector3& axis, float width)
    {
        const float sign = width >= 0 ? 1.0f : -1.0f;
        width = std::abs(width);
        return {forward.x * width + axis.x * sign, forward.y * width + axis.y * sign,
                forward.z * width + axis.z * sign};
    }
};

struct ClipBuffers {
    unsigned vertices = 0, indices = 0;
#if MKW_PSP_RACE_BENCH
    unsigned reusedIndices = 0;
#endif
    uint8_t outcodes[1024];
};

void GuardPlanes(const Frustum& f, Plane (&planes)[5])
{
    planes[0] = {f.forward, -Dot(f.forward, f.eye) - 1.005f, 1};
    const auto sides = [&](unsigned index, float w, const ScePspFVector3& axis) {
        for (float sign : {-1.0f, 1.0f}) {
            ScePspFVector3 n{f.forward.x * w + axis.x * sign,
                             f.forward.y * w + axis.y * sign,
                             f.forward.z * w + axis.z * sign};
            planes[index++] = {n, -Dot(n, f.eye), std::sqrt(w * w + 1)};
        }
    };
    sides(1, f.tanHalfFov * Aspect * 7.5f, f.right);
    sides(3, f.tanHalfFov * 13.0f, f.up);
}

unsigned Outcode(const Vertex& vertex, const Plane (&planes)[5], unsigned mask)
{
    unsigned code = 0;
    for (auto pending = mask; pending; pending &= pending - 1) {
        const auto plane = __builtin_ctz(pending);
        if (planes[plane].Evaluate(vertex.point) < 0) code |= 1u << plane;
    }
    return code;
}

unsigned SubmitWorld(const Batch& batch, unsigned vertexCount, const uint8_t* payload,
                     const Vertex* vertices, const Plane (&planes)[5], ClipBuffers& buffers)
{
    const auto* indices = reinterpret_cast<const uint16_t*>(payload + batch.indices);
    unsigned mask = 0;
    const ScePspFVector3 center{batch.center[0], batch.center[1], batch.center[2]};
    for (unsigned k = 0; k < 5; ++k)
        if (planes[k].Evaluate(center) < batch.radius * planes[k].length) mask |= 1u << k;
    const unsigned indexStart = (buffers.indices + 7) & ~7u;
    const unsigned vertexStart = (buffers.vertices + 1) & ~1u;
    if (mask && batch.count <= std::size(visibleIndices) - indexStart) {
        // The cooked batches share vertices across triangles. Compute each
        // outcode once, retaining the indexed fallback for large or sparse batches.
        const bool cached = vertexCount <= std::size(buffers.outcodes) && vertexCount < batch.count;
        if (cached) {
            unsigned anyOutside = 0;
            if ((mask & (mask - 1)) == 0) {
                const auto& plane = planes[__builtin_ctz(mask)];
                for (unsigned i = 0; i < vertexCount; ++i) {
                    const unsigned code = plane.Evaluate(vertices[i].point) < 0 ? mask : 0;
                    buffers.outcodes[i] = code;
                    anyOutside |= code;
                }
            } else {
                for (unsigned i = 0; i < vertexCount; ++i) {
                    const auto code = Outcode(vertices[i], planes, mask);
                    buffers.outcodes[i] = code;
                    anyOutside |= code;
                }
            }
            // A guard plane may intersect the batch sphere while missing every
            // indexed vertex. Submit the original geometry in that case.
            if (!anyOutside) {
#if MKW_PSP_RACE_BENCH
                buffers.reusedIndices += batch.count;
#endif
                sceGumDrawArray(GU_TRIANGLES, VertexType | GU_INDEX_16BIT,
                                batch.count, indices, vertices);
                return batch.count / 3;
            }
        }
        unsigned indexEnd = indexStart, vertexEnd = vertexStart;
        bool fits = true;
        for (unsigned i = 0; i < batch.count; i += 3) {
            const auto i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
            const auto& a = vertices[i0];
            const auto& b = vertices[i1];
            const auto& c = vertices[i2];
            const auto codeA = cached ? buffers.outcodes[i0] : Outcode(a, planes, mask);
            const auto codeB = cached ? buffers.outcodes[i1] : Outcode(b, planes, mask);
            const auto codeC = cached ? buffers.outcodes[i2] : Outcode(c, planes, mask);
            if (codeA & codeB & codeC) continue;
            const auto outside = codeA | codeB | codeC;
            if (!outside) {
                visibleIndices[indexEnd++] = i0;
                visibleIndices[indexEnd++] = i1;
                visibleIndices[indexEnd++] = i2;
                continue;
            }

            Vertex poly[2][8];
            poly[0][0] = a;
            poly[0][1] = b;
            poly[0][2] = c;
            unsigned count = 3, face = 0;
            // A clip can only create vertices inside planes that all original
            // vertices pass. It is enough to walk the planes in the outcode.
            for (auto pending = outside; pending && count; pending &= pending - 1) {
                count = CourseClip::Clip(planes[__builtin_ctz(pending)], poly[face], count, poly[face ^ 1]);
                face ^= 1;
            }
            if (count < 3) continue;
            if (vertexEnd + (count - 2) * 3 > std::size(clipped)) {
                fits = false;
                break;
            }
            for (unsigned j = 2; j < count; ++j) {
                clipped[vertexEnd++] = poly[face][0];
                clipped[vertexEnd++] = poly[face][j - 1];
                clipped[vertexEnd++] = poly[face][j];
            }
        }
        if (fits) {
            if (indexEnd > indexStart) {
                sceGumDrawArray(GU_TRIANGLES, VertexType | GU_INDEX_16BIT,
                                indexEnd - indexStart, visibleIndices + indexStart, vertices);
                buffers.indices = indexEnd;
            }
            if (vertexEnd > vertexStart) {
                sceGumDrawArray(GU_TRIANGLES, VertexType, vertexEnd - vertexStart, nullptr, clipped + vertexStart);
                buffers.vertices = vertexEnd;
            }
            return ((vertexEnd - vertexStart) + (indexEnd - indexStart)) / 3;
        }
    }
    sceGumDrawArray(GU_TRIANGLES, VertexType | GU_INDEX_16BIT, batch.count, indices, vertices);
    return batch.count / 3;
}

#endif

unsigned TextureBytes(const Texture& tex)
{
    unsigned size = 0;
    for (unsigned i = 0; i <= ((tex.flags >> 1) & 3u); ++i)
        size += (tex.width >> i) * (tex.height >> i) * 2;
    return size;
}

const uint8_t* ScrollFrames(const uint8_t* payload, const Texture& tex)
{
    return payload + tex.offset + TextureBytes(tex);
}

ScrollOffset TextureOffset(const uint8_t* scroll, unsigned tick)
{
    uint32_t count;
    std::memcpy(&count, scroll, sizeof(count));
    ScrollOffset frame;
    std::memcpy(&frame, scroll + sizeof(count) + (tick % count) * sizeof(frame), sizeof(frame));
    return frame;
}

bool Fits(size_t size, uint32_t start, size_t bytes)
{
    return start <= size && bytes <= size - start;
}

unsigned MaxIndex(const uint8_t* payload, const Batch& batch)
{
    const auto* indices = reinterpret_cast<const uint16_t*>(payload + batch.indices);
    unsigned highest = 0;
    for (unsigned i = 0; i < batch.count; ++i)
        if (indices[i] > highest) highest = indices[i];
    return highest;
}

bool Valid(const uint8_t* payload, size_t size, KartVariants& variants)
{
    if (size < sizeof(Header)) return false;
    const auto& header = *reinterpret_cast<const Header*>(payload);
    constexpr const char* version = MKW_PSP_NATIVE_DRIVE ? "WCTRACK5" : "WCTRACK2";
#if MKW_PSP_KINOKO
    const bool hasVariants = std::memcmp(header.version, "WCTRACK6", 8) == 0;
#else
    constexpr bool hasVariants = false;
#endif
    if ((!hasVariants && memcmp(header.version, version, 8)) || header.bytes != size ||
        !header.textureCount || header.textureCount > 128 || header.batchCount > MaxBatches)
        return false;
    const size_t batchesAt = sizeof(Header) + header.textureCount * sizeof(Texture);
    if (!Fits(size, batchesAt, header.batchCount * sizeof(Batch))) return false;
    if (hasVariants) {
        const auto offset = header.reserved;
        if (offset < batchesAt + header.batchCount * sizeof(Batch) || !Fits(size, offset, 1))
            return false;
        const unsigned count = payload[offset];
        if (!count || !Fits(size, offset, 1 + 2 * count + header.batchCount)) return false;
        variants = {payload + offset + 1, payload + offset + 1 + 2 * count, count};
        for (unsigned i = 0; i < count; ++i) {
            constexpr unsigned VehicleCount = MKW_PSP_KART_BANK ? 36 : 18;
            if (variants.pairs[2*i] >= 24 || variants.pairs[2*i + 1] >= VehicleCount) return false;
        }
    }
    const auto* textures = reinterpret_cast<const Texture*>(payload + sizeof(Header));
    for (unsigned i = 0; i < header.textureCount; ++i) {
        const auto& tex = textures[i];
        if (!tex.width || !tex.height || tex.width > 512 || tex.height > 512 ||
            (tex.width & (tex.width - 1)) || (tex.height & (tex.height - 1)) ||
            (tex.offset & 15)) return false;
        const unsigned mips = (tex.flags >> 1) & 3u;
#if MKW_PSP_NATIVE_DRIVE
        if ((std::min(tex.width, tex.height) >> mips) < 8) return false;
#else
        if (mips || (tex.flags & RoadTexture)) return false;
#endif
        const auto bytes = TextureBytes(tex);
        if ((tex.flags & ~(TextureSpecular | TextureScroll | RoadTexture | 7u)) ||
            !Fits(size, tex.offset, bytes))
            return false;
        if (tex.flags & TextureSpecular) {
            if ((tex.flags & (TextureScroll | RoadTexture)) ||
                !Fits(size, tex.offset, bytes + sizeof(SpecularProjection))) return false;
            SpecularProjection material;
            std::memcpy(&material, ScrollFrames(payload, tex), sizeof(material));
            const float squared = Dot(material.towardLight, material.towardLight);
            if (!(squared >= .999f && squared <= 1.001f) ||
                !std::isfinite(material.shiftU) || !std::isfinite(material.shiftV)) return false;
        }
        if (tex.flags & TextureScroll) {
            if (!Fits(size, tex.offset, bytes + sizeof(uint32_t))) return false;
            uint32_t count;
            const auto* scroll = ScrollFrames(payload, tex);
            std::memcpy(&count, scroll, sizeof(count));
            if (!count || count > MaxScrollFrames ||
                !Fits(size, tex.offset, bytes + sizeof(count) + count * sizeof(ScrollOffset)))
                return false;
            for (unsigned frame = 0; frame < count; ++frame) {
                const auto offset = TextureOffset(scroll, frame);
                if (!std::isfinite(offset.u) || !std::isfinite(offset.v)) return false;
            }
        }
    }
    const auto* batches = reinterpret_cast<const Batch*>(payload + batchesAt);
    unsigned projectedCount = 0;
    for (unsigned i = 0; i < header.batchCount; ++i) {
        const auto& batch = batches[i];
        if (variants.slots && (variants.slots[i] > variants.count ||
            bool(variants.slots[i]) != bool(batch.material >> 16 & Kart))) return false;
        const bool strip = CourseIsKartStrip(batch.material);
        if (batch.count < 3 || (!strip && batch.count % 3) || batch.count > 65535 ||
            (strip && (!(batch.material >> 16 & Kart) || (batch.material >> 16 & Blend))) ||
            ((batch.vertices | batch.indices) & 15) ||
            (batch.material & 0xffff) >= header.textureCount ||
            !Fits(size, batch.indices, batch.count * 2))
            return false;
        const auto maxIndex = MaxIndex(payload, batch);
        const auto vertexCount = maxIndex + 1;
        const auto& texture = textures[batch.material & 0xffff];
        if (!Fits(size, batch.vertices, vertexCount * sizeof(Vertex))) return false;
        if (texture.flags & TextureSpecular) {
            if ((batch.material >> 16 & (Sky | Kart | ItemBox)) ||
                vertexCount > MaxProjectedVertices - projectedCount ||
                !Fits(size, batch.vertices, vertexCount * (sizeof(Vertex) + sizeof(ScePspFVector3))))
                return false;
            const auto* normal = reinterpret_cast<const ScePspFVector3*>(
                payload + batch.vertices + vertexCount * sizeof(Vertex));
            for (unsigned j = 0; j < vertexCount; ++j) {
                const float squared = Dot(normal[j], normal[j]);
                if (!(squared >= .999f && squared <= 1.001f)) return false;
            }
            projectedCount += vertexCount;
        }
#if MKW_PSP_NATIVE_DRIVE
        batchMaxIndex[i] = maxIndex;
        batchTriangleCount[i] = batch.count / 3;
        if (strip) {
            const auto* indices = reinterpret_cast<const uint16_t*>(payload + batch.indices);
            unsigned triangles = 0;
            for (unsigned j = 2; j < batch.count; ++j) {
                triangles += indices[j - 2] != indices[j - 1] &&
                             indices[j - 1] != indices[j] && indices[j] != indices[j - 2];
            }
            if (!triangles) return false;
            batchTriangleCount[i] = triangles;
        }
        if (!(batch.material >> 16 & (Sky | Kart | ItemBox))) {
            const auto* vertices = reinterpret_cast<const Vertex*>(payload + batch.vertices);
            const auto& first = vertices[0].point;
            WorldBounds bounds{{first.x, first.x}, {first.y, first.y}, {first.z, first.z}};
            for (unsigned j = 1; j <= maxIndex; ++j) {
                const auto& point = vertices[j].point;
                bounds.x[0] = std::min(bounds.x[0], point.x);
                bounds.x[1] = std::max(bounds.x[1], point.x);
                bounds.y[0] = std::min(bounds.y[0], point.y);
                bounds.y[1] = std::max(bounds.y[1], point.y);
                bounds.z[0] = std::min(bounds.z[0], point.z);
                bounds.z[1] = std::max(bounds.z[1], point.z);
            }
            worldBounds[i] = bounds;
        }
#endif
    }
    return true;
}

void Capture(unsigned view, bool culled, const void* drawBuffer)
{
    char name[32];
    snprintf(name, sizeof(name), "view-%u-%s.ppm", view, culled ? "culled" : "full");
    auto* file = fopen(name, "wb");
    if (!file) return;
    fprintf(file, "P6\n%u %u\n255\n", Width, Height);
    const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
    const auto* pixels = reinterpret_cast<const volatile uint8_t*>(
        vram + reinterpret_cast<uintptr_t>(drawBuffer));
    uint8_t rgb[Width * 3];
    for (unsigned y = 0; y < Height; ++y) {
        const auto* src = pixels + y * Stride * PixelBytes;
        for (unsigned x = 0; x < Width; ++x) {
#if MKW_PSP_NATIVE_DRIVE
            const unsigned pixel = src[x * 2] | (src[x * 2 + 1] << 8);
            rgb[x * 3] = (pixel & 31) * 255 / 31;
            rgb[x * 3 + 1] = ((pixel >> 5) & 63) * 255 / 63;
            rgb[x * 3 + 2] = (pixel >> 11) * 255 / 31;
#else
            for (unsigned channel = 0; channel < 3; ++channel)
                rgb[x * 3 + channel] = src[x * 4 + channel];
#endif
        }
        fwrite(rgb, 1, sizeof(rgb), file);
    }
    fclose(file);
}

#if MKW_PSP_NATIVE_DRIVE
void LogDrive(const char* event, unsigned frames, unsigned elapsed, unsigned renderUs,
              unsigned triangles, const DriveState& kart, unsigned ge = 0,
              unsigned clippedCount = 0, unsigned steps = 0, unsigned updateUs = 0)
{
    RaceLog("%s frames=%u us=%u render_us=%u triangles=%u x=%.2f y=%.2f z=%.2f "
                      "heading=%.3f speed=%.2f surface=%u walls=%u respawns=%u drift_steps=%u turbo=%u "
                      "ge_wait_us=%u clipped_vertices=%u sim_steps=%u stage=%u checkpoint=%u finish_ms=%u "
                      "grip_speed=%.4f hops=%u max_hop_m=%.3f stick_x=%u left_steps=%u right_steps=%u update_us=%u\n",
                event, frames, elapsed, renderUs, triangles, kart.position.x, kart.position.y,
                kart.position.z, kart.heading, kart.speed, kart.surface, kart.walls,
                kart.respawns, kart.driftSteps, kart.miniTurbos, ge, clippedCount, steps,
                kart.stage, kart.checkpoint, kart.finishMs, kart.gripSpeedFactor, kart.hops, kart.hopHeight,
                kart.stickX, kart.steerLeftSteps, kart.steerRightSteps, updateUs);
}

#else
void Log(const char* event, unsigned view, bool culled, unsigned frames, unsigned elapsed,
         unsigned batches, unsigned triangles, unsigned renderUs)
{
    if (auto* file = fopen("course-preview.log", "a")) {
        fprintf(file, "%s view=%u cull=%u frames=%u us=%u batches=%u triangles=%u render_us=%u\n",
                event, view, culled, frames, elapsed, batches, triangles, renderUs);
        fclose(file);
    }
}
#endif
} // namespace

#if MKW_PSP_NATIVE_DRIVE
namespace {
struct GrandPrixCourse {
    unsigned id;
    const char *mesh, *hud, *archive, *rival;
};

constexpr GrandPrixCourse MushroomCup[]{
    {8, "course.psp", "race.ui", "Race/Course/beginner_course.szs", "rival.route"},
    {1, "courses/farm/course.psp", "courses/farm/race.ui", "Race/Course/farm_course.szs", "courses/farm/rival.route"},
    {2, "courses/kinoko/course.psp", "courses/kinoko/race.ui", "Race/Course/kinoko_course.szs", "courses/kinoko/rival.route"},
    {4, "courses/factory/course.psp", "courses/factory/race.ui", "Race/Course/factory_course.szs", "courses/factory/rival.route"},
};

#if MKW_PSP_QA_DIRECT_COURSE
constexpr GrandPrixCourse DirectOnlyCourses[]{
    {unsigned(Kinoko::Course::Wario_Gold_Mine),
     "courses/truck_course/course.psp", "courses/truck_course/race.ui",
     "Race/Course/truck_course.szs", "courses/truck_course/rival.route"},
    {unsigned(Kinoko::Course::GCN_Peach_Beach),
     "courses/old_peach_gc/course.psp", "courses/old_peach_gc/race.ui",
     "Race/Course/old_peach_gc.szs", "courses/old_peach_gc/rival.route"},
    {unsigned(Kinoko::Course::DS_Yoshi_Falls),
     "courses/old_falls_ds/course.psp", "courses/old_falls_ds/race.ui",
     "Race/Course/old_falls_ds.szs", "courses/old_falls_ds/rival.route"},
    {unsigned(Kinoko::Course::N64_Sherbet_Land),
     "courses/old_sherbet_64/course.psp", "courses/old_sherbet_64/race.ui",
     "Race/Course/old_sherbet_64.szs", "courses/old_sherbet_64/rival.route"},
    {unsigned(Kinoko::Course::N64_Bowsers_Castle),
     "courses/old_koopa_64/course.psp", "courses/old_koopa_64/race.ui",
     "Race/Course/old_koopa_64.szs", "courses/old_koopa_64/rival.route"},
};

constexpr bool ArchiveMatchesCourse(const GrandPrixCourse& course)
{
    constexpr std::string_view prefix = "Race/Course/";
    constexpr std::string_view suffix = ".szs";
    const std::string_view archive = course.archive;
    return course.id < std::size(Kinoko::COURSE_NAMES) &&
        archive.starts_with(prefix) && archive.ends_with(suffix) &&
        archive.substr(prefix.size(), archive.size() - prefix.size() - suffix.size()) ==
            Kinoko::COURSE_NAMES[course.id];
}

static_assert(std::all_of(std::begin(MushroomCup), std::end(MushroomCup), ArchiveMatchesCourse));
static_assert(std::all_of(std::begin(DirectOnlyCourses), std::end(DirectOnlyCourses), ArchiveMatchesCourse));
#endif

enum class RaceAction { ReturnToLicence, NextRace };

bool FileAvailable(const char* path)
{
    auto* file = fopen(path, "rb");
    if (!file) return false;
    fclose(file);
    return true;
}

struct GrandPrixSession {
    unsigned round = 0;
    unsigned totals[RaceOrder::MaxRacers]{};
    PspGrandPrixMerit::CupAwards awards;
#if MKW_PSP_ORDERED_GP
    std::optional<PspOpponentLineup::Lineup> lineup;
    uint32_t lineupSeed = 0;
#endif
#if MKW_PSP_QA_DIRECT_COURSE
    bool singleRace = false;
#endif
};

bool HasSuccessor(const GrandPrixSession& cup)
{
    if (cup.round + 1 >= std::size(MushroomCup)) return false;
    const auto& next = MushroomCup[cup.round + 1];
    return FileAvailable(next.mesh) && FileAvailable(next.hud) && FileAvailable(next.archive);
}
}

static bool RunDrive(const PspRaceRequest& request, const GrandPrixCourse& course,
                     [[maybe_unused]] GrandPrixSession& cup,
                     [[maybe_unused]] RaceAction& action)
#else
static bool RunPreview()
#endif
{
#if MKW_PSP_NATIVE_DRIVE
    const auto loadStarted = sceKernelGetSystemTimeLow();
    const RaceLogSession logSession;
#if MKW_PSP_KINOKO
    KinokoDrive driving;
    RaceHud hud;
    RaceLakitu lakitu;
    RaceWipe wipe;
    RacePause pause;
#if MKW_PSP_ORDERED_GP
    // A cup's result rows must refer to the same twelve racers in each round.
#if MKW_PSP_QA_DIRECT_COURSE
    const bool reserveOrderedArenasFirst = !cup.singleRace;
#else
    const bool reserveOrderedArenasFirst = true;
#endif
#else
    const bool reserveOrderedArenasFirst = FileAvailable("qa-ordered-field") &&
                                          FileAvailable("qa-ordered-arenas-first");
#endif
    constexpr unsigned firstTexture = 2 * FrameBytes + DepthBytes;
    RaceUiVram uiVram{reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()), firstTexture, sceGeEdramGetSize()};
    const bool courseBeforePhysics = cup.round == 0;
    if (reserveOrderedArenasFirst) {
        if (!courseBeforePhysics && !KinokoDrive::PrepareOrderedPhysicsArena("before-course", true))
            return false;
    } else if (!hud.Load(course.hud) || !pause.Load()) {
        return false;
    }
#else
    Driving driving;
#endif
    RaceLog("gp-course id=%u round=%u\n", course.id, cup.round + 1);
    LogDrive("loading", 0, 0, 0, 0, driving.State());
#endif
#if MKW_PSP_KINOKO
    // Keep the aligned course buffer across menu visits, as the physics
    // arena does. Reallocating it can fail once the PSP heap fragments.
    static CourseBuffer courseStorage;
#else
    CourseBuffer courseStorage;
#endif
    KartVariants variants;
#if MKW_PSP_KART_BANK
    std::optional<PspOpponentLineup::Lineup> orderedField;
    uint32_t lineupSeed = 0;
#if MKW_PSP_ORDERED_GP
    if (reserveOrderedArenasFirst) {
        if (cup.lineup) {
            orderedField = cup.lineup;
            lineupSeed = cup.lineupSeed;
        } else {
            lineupSeed = std::rotl(sceKernelGetSystemTimeLow(), 24);
        }
#if MKW_PSP_RACE_BENCH
        // Pinned replays provide an explicit ordered-field seed. Normal
        // races keep the local system-counter seed when the file is absent.
        if (auto* marker = std::fopen("qa-ordered-field", "rb")) {
            const bool validSeed = std::fread(&lineupSeed, sizeof(lineupSeed), 1, marker) == 1 &&
                std::fgetc(marker) == EOF;
            std::fclose(marker);
            if (!validSeed) return false;
        }
#endif
#else
    if (auto* marker = std::fopen("qa-ordered-field", "rb")) {
        const bool validSeed = std::fread(&lineupSeed, sizeof(lineupSeed), 1, marker) == 1 &&
                std::fgetc(marker) == EOF;
        std::fclose(marker);
        if (!validSeed) return false;
#endif
        if (!orderedField) {
            PspKartBank::Bank bank;
            if (!bank.Load()) return false;
            const PspCourseBank::RacerPair player{uint8_t(request.driver), uint8_t(request.vehicle)};
            orderedField = PspOpponentLineup::Select(bank.Entries(), player, PspRaceDriverWeights,
                    request.unlockedDrivers, request.eligibleOpponentVehicles, lineupSeed);
            if (!orderedField) {
                RaceLog("ordered-field-selection-failed masks=%08lx,%016llx\n",
                        static_cast<unsigned long>(request.unlockedDrivers),
                        static_cast<unsigned long long>(request.eligibleOpponentVehicles));
                return false;
            }
#if MKW_PSP_ORDERED_GP
            cup.lineup = orderedField;
            cup.lineupSeed = lineupSeed;
#endif
        }
        RaceLog("ordered-field-selection seed=%08lx\n", static_cast<unsigned long>(lineupSeed));
        for (unsigned slot = 0; slot < orderedField->size(); ++slot) {
            const auto& pair = (*orderedField)[slot];
            RaceLog("ordered-bank slot=%u driver=%u vehicle=%u\n", slot,
                    unsigned(pair.driver), unsigned(pair.vehicle));
        }
    }
    const auto roster = orderedField ? std::span<const PspCourseBank::RacerPair>(*orderedField) :
            std::span<const PspCourseBank::RacerPair>{};
    PspCourseBank::Loaded loaded;
    if (orderedField) {
        constexpr size_t CourseWorkspaceBytes = 10876425;
        char indexPath[96];
        const auto length = std::snprintf(indexPath, sizeof(indexPath), "%s.field", course.mesh);
        if (length < 0 || unsigned(length) >= sizeof(indexPath)) return false;
        loaded = PspCourseBank::Indexed::Load(courseStorage, roster, CourseWorkspaceBytes,
                                              indexPath, course.mesh, "karts.psp");
        RaceLog("ordered-compact-payload bytes=%lu reserve=%lu\n", static_cast<unsigned long>(loaded.size),
                static_cast<unsigned long>(CourseWorkspaceBytes));
    } else {
        loaded = PspCourseBank::Load(courseStorage, request.driver, request.vehicle, course.mesh);
    }
    auto* payload = loaded.payload;
    const auto size = loaded.size;
    if (!payload || !Valid(payload, size, variants)) {
        RaceLog("banked-course-load-failed driver=%u vehicle=%u\n", request.driver, request.vehicle);
#if MKW_PSP_QA_DIRECT_COURSE
        if (cup.singleRace)
            std::printf("qa-direct-course invalid-scenery-or-bank-pair path=%s\n", course.mesh);
#endif
        return false;
    }
#else
#if MKW_PSP_NATIVE_DRIVE
    auto* file = fopen(course.mesh, "rb");
#else
    auto* file = fopen("course.psp", "rb");
#endif
    if (!file) return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long size = ftell(file);
    if (size < long(sizeof(Header)) || size > 12 * 1024 * 1024 || fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return false;
    }
    auto* payload = courseStorage.Reserve(size);
    if (!payload) {
        fclose(file);
#if MKW_PSP_NATIVE_DRIVE
        RaceLog("course-buffer-allocation-failed bytes=%ld\n", size);
#endif
        return false;
    }
    const auto bytes = fread(payload, 1, size, file);
    fclose(file);
    if (bytes != size_t(size) || !Valid(payload, size, variants)) return false;
#endif
    sceKernelDcacheWritebackRange(payload, size);
    const auto& header = *reinterpret_cast<const Header*>(payload);
    const auto* textures = reinterpret_cast<const Texture*>(payload + sizeof(Header));
    const auto* batches = reinterpret_cast<const Batch*>(textures + header.textureCount);
    const auto* start = header.start;
    const auto yaw = header.heading * 0.01745329252f;
#if MKW_PSP_NATIVE_DRIVE
    auto race = request;
    unsigned kartSlot = 0;
    unsigned rivalSlot = 0;
#if MKW_PSP_KINOKO
    race.driver = 7;
    race.vehicle = 1;
    if (variants.count) {
        kartSlot = 1;
        for (unsigned i = 0; i < variants.count; ++i) {
            if (variants.pairs[2*i] == request.driver && variants.pairs[2*i + 1] == request.vehicle) {
                kartSlot = i + 1;
                break;
            }
        }
        race.driver = variants.pairs[2*(kartSlot - 1)];
        race.vehicle = variants.pairs[2*(kartSlot - 1) + 1];
    }
#if MKW_PSP_QA_DIRECT_COURSE
    if (cup.singleRace && (!kartSlot || race.driver != request.driver || race.vehicle != request.vehicle)) {
        std::puts("qa-direct-course pair-not-packaged");
        return false;
    }
#endif
    const int rivalDriver = race.driver == 0 ? 7 : 0;
    for (unsigned i = 0; i < variants.count; ++i) {
        if (variants.pairs[2*i] == rivalDriver && variants.pairs[2*i + 1] == 1) {
            rivalSlot = i + 1;
            break;
        }
    }
    unsigned pauseVramStart = 0, pauseVramEnd = 0;
    if (reserveOrderedArenasFirst) {
        if (!KinokoDrive::PrepareOrderedPhysicsArena("after-course-before-hud", courseBeforePhysics))
            return false;
        const bool hudLoaded = hud.Load(course.hud, &uiVram);
        pauseVramStart = (uiVram.next + 63u) & ~63u;
        if (!hudLoaded || !pause.Load(&uiVram)) {
            RaceLog("ordered-hud-allocation-failed\n");
            return false;
        }
        pauseVramEnd = uiVram.next;
        RaceLog("ordered-hud-vram bytes=%u world_cache_bytes=%u\n", uiVram.next - firstTexture,
                uiVram.limit - uiVram.next);
        KinokoDrive::PrepareOrderedPhysicsArena("after-hud", false);
    }
    const bool drivingLoaded = driving.Load(start, yaw, race, rivalSlot ? rivalDriver : -1,
                                            course.id, course.archive, course.rival, roster, lineupSeed,
                                            cup.round, cup.totals);
    if (!driving.HasRival()) rivalSlot = 0;
#if MKW_PSP_COURSE_ACTORS
    CourseActors courseActors;
    const char* actorPath = MKW_PSP_FARM_ACTORS && course.id == 1 ? "courses/farm/actors.psp" :
        MKW_PSP_GORGE_ACTORS && course.id == 2 ? "courses/kinoko/actors.psp" : nullptr;
    if (drivingLoaded && actorPath && !courseActors.Load(actorPath, course.id)) {
        RaceLog("course-actors-load-failed path=%s\n", actorPath);
        return false;
    }
    if (reserveOrderedArenasFirst && drivingLoaded && course.id == 1)
        RaceLog("ordered-farm-actors-loaded path=courses/farm/actors.psp\n");
#endif
#else
    const bool drivingLoaded = driving.Load(start, yaw, race);
#endif
    if (!drivingLoaded) {
#if MKW_PSP_KINOKO
        LogDrive(driving.LoadError(), 0, 0, 0, 0, driving.State());
#else
        LogDrive("collision-load-failed", 0, 0, 0, 0, driving.State());
#endif
        return false;
    }
#if MKW_PSP_KINOKO
    const bool lakituLoaded = lakitu.Load();
    wipe.Load();
    if (reserveOrderedArenasFirst && !lakituLoaded) {
        RaceLog("ordered-lakitu-assets-load-failed\n");
        return false;
    }
    if (reserveOrderedArenasFirst)
        KinokoDrive::PrepareOrderedPhysicsArena("after-actors", false);
    const bool drawOrderedField = !roster.empty();
    std::array<unsigned, RaceOrder::MaxRacers> frontWheelCount{};
    frontWheelCount[0] = driving.FrontWheelCount(0);
    if (rivalSlot) frontWheelCount[1] = driving.FrontWheelCount(1);
    if (drawOrderedField) {
        if (!hud.LoadRanks()) {
            RaceLog("ordered-rank-atlas-load-failed\n");
            return false;
        }
        if (!variants.slots || variants.count != roster.size() || driving.RacerCount() != roster.size())
            return false;
        for (unsigned slot = 0; slot < roster.size(); ++slot) {
            KinokoDrive::RacerModelIds ids{};
            const auto& pair = roster[slot];
            if (!driving.RacerModel(slot, ids) || ids.driver != pair.driver || ids.vehicle != pair.vehicle ||
                variants.pairs[2 * slot] != pair.driver || variants.pairs[2 * slot + 1] != pair.vehicle)
                return false;
            frontWheelCount[slot] = driving.FrontWheelCount(slot);
            RaceLog("ordered-render-slot slot=%u driver=%u vehicle=%u front_wheels=%u\n",
                    slot, ids.driver, ids.vehicle, frontWheelCount[slot]);
        }
    }
    unsigned renderedField = 0;
#endif
    const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr());
    const uint8_t* textureData[128]{};
#if MKW_PSP_KINOKO
    bool hasDistantBoxes = false;
    float itemBoxRadiusSquared = 0;
#endif
    uint16_t drawBatches[MaxBatches];
    unsigned drawCount = 0;
    bool usedTextures[128]{};
#if MKW_PSP_KINOKO
    if (!driving.GrandPrix() && variants.count) kartSlot = 1;
    if (driving.GrandPrix())
        RaceLog("race-kart driver=%u vehicle=%u model_slot=%u\n", race.driver, race.vehicle, kartSlot);
#if MKW_PSP_RACE_BENCH
    RaceLog("race-map-portrait driver=%u region=%u\n", race.driver, hud.Portrait(race.driver));
    if (rivalSlot) RaceLog("rival-map-portrait driver=%d region=%u\n", rivalDriver, hud.Portrait(rivalDriver));
#endif
#endif
    for (unsigned i = 0; i < header.batchCount; ++i) {
        if (!drawOrderedField && variants.slots && variants.slots[i] && variants.slots[i] != kartSlot &&
            variants.slots[i] != rivalSlot) continue;
        drawBatches[drawCount++] = i;
        usedTextures[batches[i].material & 0xffff] = true;
#if MKW_PSP_KINOKO
        const auto& batch = batches[i];
        const unsigned flags = batch.material >> 16;
        hasDistantBoxes |= flags & ItemFar;
        if (flags & ItemBox) {
            const auto* vertices = reinterpret_cast<const Vertex*>(payload + batch.vertices);
            for (unsigned j = 0; j <= batchMaxIndex[i]; ++j)
                itemBoxRadiusSquared = std::max(itemBoxRadiusSquared, Dot(vertices[j].point, vertices[j].point));
        }
#endif
    }
#if MKW_PSP_KINOKO
    // Radius about the model origin encloses the shell at any spin and tilt,
    // and the question mark at any billboard angle.
    const float itemBoxRadius = std::sqrt(itemBoxRadiusSquared) + 0.02f;
#endif
    unsigned textureAt = 2 * FrameBytes + DepthBytes;
#if MKW_PSP_KINOKO
    const bool reusePauseVram = drawOrderedField && reserveOrderedArenasFirst &&
        pauseVramStart < pauseVramEnd;
    if (reserveOrderedArenasFirst) textureAt = reusePauseVram ? pauseVramStart : uiVram.next;
    bool pauseOwnsWorkspace = false;
    const auto inPauseWorkspace = [&](uintptr_t address) {
        return reusePauseVram && address >= vram + pauseVramStart && address < vram + pauseVramEnd;
    };
#endif
    const unsigned edramBytes = sceGeEdramGetSize();
    const unsigned thirdFrameOffset = edramBytes - FrameBytes;
#if MKW_PSP_KINOKO
    const bool tripleBuffer = reusePauseVram && thirdFrameOffset >= uiVram.next;
#else
    constexpr bool tripleBuffer = false;
#endif
    const unsigned vramSize = tripleBuffer ? thirdFrameOffset : edramBytes;
    unsigned pendingFrame = UINT32_MAX;
    const auto currentFrame = [&]() -> unsigned {
        void* address = nullptr;
        int stride = 0, format = 0;
        if (sceDisplayGetFrameBuf(&address, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE) < 0)
            return UINT32_MAX;
        constexpr uintptr_t AddressMask = 0x1fffffffu;
        return (reinterpret_cast<uintptr_t>(address) & AddressMask) - (vram & AddressMask);
    };
    unsigned textureLimit = vramSize;
#if MKW_PSP_KINOKO
#if MKW_PSP_ITEM_AUDIO
    ItemSound::RaceAudio itemAudio;
#if MKW_PSP_MUSHROOM_FX
    std::array<uint8_t, 8 + 36 * 48> boostSocketBytes{};
    BoostEffects::SocketBank boostSockets;
    bool boostSocketTrace = false;
    static BoostEffects::RingArt boostRing;
    const bool boostRingReady = driving.GrandPrix() && boostRing.Load();
    if (driving.GrandPrix()) {
        if (auto* socketFile = std::fopen("boost-sockets.psp", "rb")) {
            const bool complete = std::fread(boostSocketBytes.data(), 1, boostSocketBytes.size(), socketFile)
                                  == boostSocketBytes.size() && std::fgetc(socketFile) == EOF;
            std::fclose(socketFile);
            boostSocketTrace = complete && boostSockets.Bind(boostSocketBytes);
        }
    }
#endif
    if (driving.GrandPrix() && itemAudio.Load()) {
        const_cast<GrandPrixItems&>(driving.CourseItems()).BindSound(
            &itemAudio, ItemSound::RaceAudio::Play, ItemSound::RaceAudio::Hold,
            ItemSound::RaceAudio::PlayBox);
        RaceLog("item-audio ready=1\n");
    }
#endif
#if MKW_PSP_HIGH_ITEM_BOX
    ItemBoxVisual::Model highBox;
    const bool highBoxArt = FrameFormat == GU_PSM_5650 && driving.GrandPrix() &&
        textureAt + BananaVisual::ScratchBytes <= vramSize && highBox.Load();
    ItemBoxVisual::Model distantBox;
    const bool distantBoxArt = highBoxArt && distantBox.Load(true, &driving,
        [](void* context, size_t bytes) -> uint8_t* {
            auto& race = *static_cast<KinokoDrive*>(context);
            return static_cast<uint8_t*>(race.AllocateRaceArt(bytes, RaceLeaderboard::AtlasBytes()));
        });
    if (driving.GrandPrix()) {
        RaceLog("item-box-high-art loaded=%u\n", unsigned(highBoxArt));
        RaceLog("item-box-distant-art loaded=%u\n", unsigned(distantBoxArt));
    }
#endif
#if MKW_PSP_PICKUP_FX
    ItemPickup::PickupVisual pickupArt;
    const bool pickupArtLoaded = driving.GrandPrix() && pickupArt.Load();
#endif
#if MKW_PSP_OTHER_ITEM_VISUALS
    ItemModelVisual::Model<4, 3> bombArt;
    ItemModelVisual::Model<1, 3> bombBlastArt;
    ItemModelVisual::Model<0, 6> fakeBoxArt;
    ItemModelVisual::Model<1, 1> cloudArt;
    std::array<bool, 4> firstItemLoad{true, true, true, true};
#endif
#if MKW_PSP_BLOOPER_BATCH
    BlooperInk::Visual blooperInk;
    ItemModelVisual::Model<3, 2> blooperBody;
    bool blooperBodyReady = false, blooperBodyAttempted = false;
    unsigned lastInkFrame = 0;
    bool blooperInkReady = false, blooperLoadAttempted = false;
#endif
    static BananaVisual::Model bananaModel;
    const bool bananaArt = FrameFormat == GU_PSM_5650 && driving.GrandPrix() &&
        textureAt + BananaVisual::ScratchBytes <= vramSize && bananaModel.Load();
    static std::array<ShellVisual::Model, 2> shellModels;
    std::array<bool, 2> shellArt{};
    static ShellVisual::BlueModel blueModel;
    struct ShellRaceStorage {
        std::array<ShellVisual::Model, 2>& models;
        ShellVisual::BlueModel& blue;

        ~ShellRaceStorage()
        {
            for (auto& model : models) model.ReleaseRaceStorage();
            blue.ReleaseRaceStorage();
        }
    } shellRaceStorage{shellModels, blueModel};
#if MKW_PSP_BULLET_BATCH
    BulletVisual::Model bulletModel;
    bool bulletArt = false, bulletLoadAttempted = false;
#endif
    bool blueArt = false;
    if (FrameFormat == GU_PSM_5650 && driving.GrandPrix() &&
            textureAt + BananaVisual::ScratchBytes <= vramSize) {
        const auto allocate = [](void* context, size_t bytes) -> uint8_t* {
            auto& race = *static_cast<KinokoDrive*>(context);
            return static_cast<uint8_t*>(race.AllocateRaceArt(bytes, RaceLeaderboard::AtlasBytes()));
        };
        shellArt[0] = shellModels[0].Load("koura_green.psp", &driving, allocate);
        shellArt[1] = shellModels[1].Load("koura_red.psp", &driving, allocate);
        blueArt = blueModel.Load("togezo_koura.psp", &driving, allocate);
        RaceLog("shell-art green=%u red=%u blue=%u\n",
                unsigned(shellArt[0]), unsigned(shellArt[1]), unsigned(blueArt));
    }
    const bool needsItemScratch = bananaArt || shellArt[0] || shellArt[1] || blueArt
#if MKW_PSP_HIGH_ITEM_BOX
        || highBoxArt
#endif
        ;
    if (needsItemScratch) textureLimit -= BananaVisual::ScratchBytes;
#endif
#if MKW_PSP_KINOKO
    const unsigned kartGeometryBase = (textureAt + 15u) & ~15u;
    std::array<uint16_t, MaxBatches> residentKartVertices{}, residentKartIndices{};
    if (drawOrderedField && course.id == MushroomCup[0].id) {
        // Upload the chassis, wheels and straight-driving pose first. Other
        // poses can draw the same data from main memory.
        const auto upload = [&](unsigned offset, unsigned size) -> uint16_t {
            const unsigned start = (textureAt + 15u) & ~15u;
            if (start > textureLimit || size > textureLimit - start) return 0;
            const auto block = (start - kartGeometryBase) / 16u + 1u;
            if (block > UINT16_MAX) return 0;
            auto* destination = reinterpret_cast<uint8_t*>((vram + start) | 0x40000000u);
            std::memcpy(destination, payload + offset, size);
            textureAt = start + size;
            return block;
        };
        unsigned uploadedVertices = 0, uploadedIndices = 0;
        // The cooked bank can repeat a mesh across vehicles, wheel parts or
        // driver poses. The GE can address one immutable copy in video memory.
        const auto residentCopy = [&](unsigned draw, unsigned offset, unsigned size, bool vertices) {
            for (unsigned previous = 0; previous < draw; ++previous) {
                const auto index = drawBatches[previous];
                const auto& earlier = batches[index];
                const auto block = vertices ? residentKartVertices[index] : residentKartIndices[index];
                if (!block) continue;
                const unsigned earlierOffset = vertices ? earlier.vertices : earlier.indices;
                const unsigned earlierBytes = vertices ? (batchMaxIndex[index] + 1u) * sizeof(Vertex)
                                                       : earlier.count * sizeof(uint16_t);
                if (size == earlierBytes && (offset == earlierOffset ||
                        std::memcmp(payload + offset, payload + earlierOffset, size) == 0)) {
                    return block;
                }
            }
            return upload(offset, size);
        };
        for (unsigned draw = 0; draw < drawCount; ++draw) {
            const auto i = drawBatches[draw];
            const auto& batch = batches[i];
            const auto flags = CourseDrawMaterial(batch.material) >> 16;
            if (!(flags & Kart) || ((flags >> DriverFrameShift) & 7u) > 1) continue;
            residentKartVertices[i] = residentCopy(draw, batch.vertices,
                    (batchMaxIndex[i] + 1u) * sizeof(Vertex), true);
            uploadedVertices += residentKartVertices[i] != 0;
        }
        for (unsigned draw = 0; draw < drawCount; ++draw) {
            const auto i = drawBatches[draw];
            if (!residentKartVertices[i]) continue;
            const auto& batch = batches[i];
            residentKartIndices[i] = residentCopy(draw, batch.indices,
                    batch.count * sizeof(uint16_t), false);
            uploadedIndices += residentKartIndices[i] != 0;
        }
        RaceLog("ordered-kart-vram bytes=%u vertices=%u indices=%u\n",
                textureAt > kartGeometryBase ? textureAt - kartGeometryBase : 0,
                uploadedVertices, uploadedIndices);
    }
    const auto residentAddress = [&](uint16_t block) {
        return vram + kartGeometryBase + (unsigned(block) - 1u) * 16u;
    };
#endif
    // Prioritize road mips in the video RAM available for textures.
    for (bool road : {true, false}) {
        for (unsigned i = 0; i < header.textureCount; ++i) {
            const auto& texture = textures[i];
            if (bool(texture.flags & RoadTexture) != road || !usedTextures[i]) continue;
            const auto bytes = TextureBytes(texture);
            // A cooked texture can share its immutable mip data with another
            // material. Reuse the resident copy if an earlier draw loads it.
            for (unsigned j = 0; j < i; ++j) {
                if (textureData[j] && textures[j].offset == texture.offset && TextureBytes(textures[j]) == bytes) {
                    textureData[i] = textureData[j];
                    break;
                }
            }
            if (textureData[i]) continue;
            if (textureAt + bytes > textureLimit) {
                textureData[i] = payload + texture.offset;
                continue;
            }
            auto* uncached = reinterpret_cast<uint8_t*>((vram + textureAt) | 0x40000000u);
            std::memcpy(uncached, payload + texture.offset, bytes);
            textureData[i] = reinterpret_cast<const uint8_t*>(vram + textureAt);
            textureAt += bytes;
        }
    }
#if MKW_PSP_KINOKO
    LogDrive(driving.GrandPrix() ? "grand-prix" : "ghost-benchmark", 0, 0, 0, 0, driving.State());
#endif
    LogDrive("loaded", 0, sceKernelGetSystemTimeLow() - loadStarted, 0, 0, driving.State());
#else
    const ScePspFVector3 forward{std::sin(yaw), 0, std::cos(yaw)};
    Camera cameras[] = {
        {{start[0] + forward.x*12, start[1]+15, start[2] + forward.z*12},
         {start[0] + forward.x*90, start[1]+4, start[2] + forward.z*90}},
        {{-226, 100, 260}, {-80, 18, 60}},
        {{141, 64, -113}, {25, 28, 60}},
    };
    constexpr unsigned views = sizeof(cameras) / sizeof(cameras[0]);
#endif

    sceDisplaySetMode(0, Width, Height);
    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(FrameFormat, nullptr, Stride);
    sceGuDispBuffer(Width, Height, reinterpret_cast<void*>(FrameBytes), Stride);
    sceGuDepthBuffer(reinterpret_cast<void*>(2 * FrameBytes), Stride);
    sceGuOffset(2048 - Width / 2, 2048 - Height / 2);
    sceGuViewport(2048, 2048, Width, Height);
    sceGuScissor(0, 0, Width, Height);
    sceGuEnable(GU_SCISSOR_TEST);
#if MKW_PSP_NATIVE_DRIVE
    sceGuEnable(GU_DITHER);
#endif
    sceGuDepthRange(65535, 0);
    sceGuClearDepth(0);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexScale(1, 1);
    sceGuTexOffset(0, 0);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceGuDisplay(GU_TRUE);
#if MKW_PSP_NATIVE_DRIVE
    if (tripleBuffer)
        RaceLog("race-triple-buffer active=1 front=%x third=%x\n", currentFrame(), thirdFrameOffset);
#endif

    unsigned frames = 0, renderTotal = 0, textureTick = 0;
    uint32_t windowStart = sceKernelGetSystemTimeLow();
#if MKW_PSP_NATIVE_DRIVE
    uint32_t simulationAt = windowStart;
#if MKW_PSP_KINOKO
    // 60,000 / 1,001 updates per second, without rounding each update to microseconds.
    constexpr uint32_t StepDenominator = 1001000000, StepNumerator = 60000;
    uint64_t accumulated = 0;
#else
    constexpr uint32_t StepDenominator = 16667, StepNumerator = 1;
    uint32_t accumulated = 0;
#endif
    const bool analogInput = sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG) >= 0;
    PspButtonEdges buttonEdges;
    buttonEdges.Reset();
    unsigned total = 0, lastTriangles = 0, geTotal = 0, clippedTotal = 0, steps = 0, updateTotal = 0;
#if MKW_PSP_RACE_BENCH
    unsigned sampleLogTotal = 0, sampleLogMax = 0;
    unsigned reusedIndices = 0;
    const bool legacyMaterialState = [] {
        auto* marker = fopen("qa-legacy-material-state", "rb");
        if (!marker) return false;
        fclose(marker);
        return true;
    }();
    unsigned materialChanges = 0, textureBinds = 0, stateUpdates = 0;
#if MKW_PSP_KINOKO
    const bool legacyItemMatrices = [] {
        auto* marker = fopen("qa-legacy-item-matrices", "rb");
        if (!marker) return false;
        fclose(marker);
        return true;
    }();
    unsigned itemMatrixBuilds = 0, itemMatrixReuses = 0, itemBillboards = 0;
#endif
    const bool traceTerrain = [] {
        auto* marker = fopen("qa-terrain-frustum", "rb");
        if (!marker) return false;
        fclose(marker);
        return true;
    }();
    const bool traceIndexReuse = [] {
        auto* marker = fopen("qa-clip-index-reuse", "rb");
        if (!marker) return false;
        fclose(marker);
        return true;
    }();
#endif
#if !MKW_PSP_RACE_BENCH
    constexpr bool legacyMaterialState = false;
#if MKW_PSP_KINOKO
    constexpr bool legacyItemMatrices = false;
#endif
#endif
    bool acceptThrottle = false;
#if MKW_PSP_RACE_BENCH
    unsigned benchRaceStep = 0;
#if MKW_PSP_KINOKO
#if MKW_PSP_QA_DIRECT_COURSE
    const bool allowBenchInput = !cup.singleRace;
#else
    constexpr bool allowBenchInput = true;
#endif
    bool inputGap = false, snapshotOnly = false;
    if (auto* marker = allowBenchInput ? fopen("qa-input-gap", "rb") : nullptr) {
        inputGap = true;
        snapshotOnly = fgetc(marker) == '0';
        fclose(marker);
    }
#endif
    RaceBenchRoute benchRoute;
#if MKW_PSP_KINOKO
    const bool benchGrandPrixRoute = allowBenchInput && !cup.round &&
        driving.GrandPrix() && benchRoute.Load();
    const bool benchFullRace = !allowBenchInput || cup.round || !driving.GrandPrix() ||
        benchGrandPrixRoute || FileAvailable("qa-ordered-cpu");
#else
    constexpr bool benchGrandPrixRoute = false;
    constexpr bool benchFullRace = false;
#endif
    if (benchGrandPrixRoute) RaceLog("qa-grand-prix-route\n");
#if MKW_PSP_KINOKO
    unsigned captureRaceTicks[8]{}, captureRaceCount = 0, captureRaceNext = 0;
    if (auto* marker = fopen("qa-race-capture-ticks", "rb")) {
        unsigned tick;
        while (captureRaceCount < std::size(captureRaceTicks) && fscanf(marker, "%u", &tick) == 1) {
            if (tick < 60 || tick >= 18000 ||
                (captureRaceCount && tick <= captureRaceTicks[captureRaceCount - 1])) break;
            captureRaceTicks[captureRaceCount++] = tick;
        }
        fclose(marker);
    }
    const auto raceCaptureDue = [&] {
        return captureRaceNext < captureRaceCount && driving.State().stage == 2 &&
            (driving.RaceTimeMs() * 60 + 500) / 1001 == captureRaceTicks[captureRaceNext];
    };
    int launchHoldAt = -1;
    if (auto* marker = allowBenchInput ? fopen("qa-gp-launch", "rb") : nullptr) {
        int ticks;
        if (driving.GrandPrix() && fscanf(marker, "%d", &ticks) == 1 && ticks >= 0 &&
            ticks <= driving.CountdownRemaining())
            launchHoldAt = ticks;
        fclose(marker);
    }
    unsigned benchRoulettePress = 0, benchRouletteHold = 0, rouletteHoldLeft = 0;
    if (auto* marker = allowBenchInput ? fopen("qa-gp-roulette-input", "rb") : nullptr) {
        if (fscanf(marker, "%u %u", &benchRoulettePress, &benchRouletteHold) != 2 ||
            benchRoulettePress > 185 || benchRouletteHold > 600)
            benchRoulettePress = 0;
        fclose(marker);
    }
    bool benchUseItems = false;
    unsigned nextBenchItemUse = 0;
    if (auto* marker = allowBenchInput ? fopen("qa-gp-item-use", "rb") : nullptr) {
        fclose(marker);
        benchUseItems = true;
    }
    bool benchFinishFlow = false, benchAutoContinue = false;
    uint32_t resultsOpenedAt = 0;
    if (auto* marker = fopen("qa-gp-finish-flow", "rb")) {
        // "manual" keeps the normal Results controls with the timed route.
        benchFinishFlow = benchGrandPrixRoute;
        benchAutoContinue = benchFinishFlow && fgetc(marker) != 'm';
        fclose(marker);
    }
#endif
    int benchWheelSteering = 0;
    if (auto* marker = fopen("qa-gp-wheel-steer", "rb")) {
        const int mode = fgetc(marker);
        benchWheelSteering = mode == 'r' ? 1 : mode == 'a' ? 2 : -1;
        fclose(marker);
    }
    bool benchSteering = false;
    if (auto* marker = fopen("qa-gp-steer", "rb")) {
        fclose(marker);
        benchSteering = true;
    }
    bool benchFourStages = false;
    if (auto* marker = fopen("qa-ge-four-stages", "rb")) {
        fclose(marker);
        benchFourStages = true;
        RaceLog("qa-ge-four-stages\n");
    }
#if MKW_PSP_KINOKO
    if (auto* marker = fopen("qa-gp-full-boxes", "rb")) {
        fclose(marker);
        hasDistantBoxes = false;
    }
#endif
#endif
#if MKW_PSP_KINOKO
    bool rearView = false;
    unsigned trialFrames = 0;
    uint32_t trialStart = 0;
    bool trialLogged = false;
    bool resultsShown = false;
    RaceLeaderboard leaderboard;
    RaceLeaderboard::Row resultRows[RaceOrder::MaxRacers]{};
    unsigned resultCount = 0;
    using ResultPage = RaceLeaderboard::Page;
    ResultPage resultPage = ResultPage::Race;
    enum class ResultStage { Table, LeavingTable, EndMenu };
    ResultStage resultStage = ResultStage::Table;
    unsigned resultFrames = 0, resultExit = 0, resultTimeout = 600;
    const bool lastCourse = cup.round + 1 == std::size(MushroomCup);
#if MKW_PSP_QA_DIRECT_COURSE
    const bool finalRound = lastCourse || cup.singleRace;
#else
    const bool finalRound = lastCourse;
#endif
    const bool canAdvance = finalRound || HasSuccessor(cup);
    RaceLeaderboard::Row cupRows[RaceOrder::MaxRacers]{};
#endif
    constexpr bool culled = true;
#else
    unsigned view = 0, previous = 0;
    bool culled = true;
#endif
    bool capture = false;
    if (auto* marker = fopen("qa-preview-capture", "rb")) {
        fclose(marker);
        capture = true;
    }
    unsigned captured = 0;
    const void* drawBuffer = nullptr;
#if MKW_PSP_KINOKO
    bool captureBanners = false;
    unsigned capturedBanners = 0;
    RaceBanner displayedBanner{};
    if (auto* marker = fopen("qa-race-banners", "rb")) {
        fclose(marker);
        captureBanners = true;
    }
#endif
    ScePspFVector3 worldUp{0, 1, 0};
#if MKW_PSP_RACE_BENCH
    while (total < 18000 && (benchFullRace || benchRaceStep < 620)) {
#else
    for (;;) {
#endif
        SceCtrlData input{};
#if MKW_PSP_NATIVE_DRIVE
        if (PspHomeExitRequested()) break;
        unsigned pressed = 0;
#if MKW_PSP_RACE_BENCH && MKW_PSP_KINOKO
        const bool probing = inputGap && driving.State().stage == 2 && driving.RaceTimeMs() >= 1001;
        if (probing) {
            inputGap = false;
            RaceLog("input-gap-begin race_ms=%u\n", driving.RaceTimeMs());
            sceKernelDelayThread(350000);
        }
        const bool validInput = buttonEdges.Poll(input, pressed, !snapshotOnly);
        if (probing) RaceLog("input-gap-end held=%04x pressed=%04x\n", input.Buttons, pressed);
#else
        const bool validInput = buttonEdges.Poll(input, pressed);
#endif
        if (!validInput) input.Buttons = 0;
        if (!validInput || !analogInput) input.Lx = input.Ly = 128;
#else
        sceCtrlPeekBufferPositive(&input, 1);
        const unsigned pressed = input.Buttons & ~previous;
        previous = input.Buttons;
#endif
#if MKW_PSP_KINOKO
        const bool wasPaused = pause.Active();
        const auto banner = driving.Banner();
        const bool grandPrix = driving.GrandPrix();
        const bool finished = grandPrix && driving.State().finishMs;
        const bool results = finished && banner.id == 5 && banner.frame >= RaceHud::BannerFrames;
        if (results) {
            // The first update after the finish cue has not shown Results yet.
            // An input received during the cue must not dismiss this screen.
            const bool resultsWereVisible = resultsShown;
            if (!resultsShown) {
                resultsShown = true;
                RaceLog("results-open race_ms=%u place=%u\n", driving.State().finishMs, driving.Place());
                const unsigned count = driving.RacerCount();
                const unsigned localRank = driving.Place();
                void* const resultAtlas = drawOrderedField
                        ? driving.AllocateResultAtlas(RaceLeaderboard::AtlasBytes()) : nullptr;
                if (localRank && localRank <= count &&
                        (!drawOrderedField || resultAtlas) &&
                        leaderboard.Load(pause.LeaderboardOffset(), resultAtlas)) {
                    for (unsigned slot = 0; slot < count; ++slot) {
                        KinokoDrive::RacerModelIds ids{};
                        const unsigned rank = driving.RacerPlace(slot);
                        if (!rank || rank > count || !driving.RacerModel(slot, ids)) break;
                        const unsigned points = RaceLeaderboard::Points(count, rank);
                        resultRows[rank - 1] =
                            {ids.driver, rank, points, cup.totals[slot] + points,
                             slot == 0, driving.RacerFinishMs(slot)};
                        ++resultCount;
                    }
                    if (resultCount == count) {
                        if (drawOrderedField && count == RaceOrder::MaxRacers) {
                            const unsigned missing = PspGrandPrixMerit::AllSources & ~driving.MeritSources();
                            if (const auto merit = driving.CompletedMerit(course.id, request.engine)) {
                                if (cup.awards.Record(cup.round, *merit))
                                    RaceLog("gp-merit-record round=%u course=%u engine=%u min=%d max=%d missing=%02x\n",
                                            cup.round + 1, course.id, request.engine, merit->minimum,
                                            merit->maximum, missing);
                            } else {
                                RaceLog("gp-merit-unavailable round=%u missing=%02x cadence_pending=%u\n",
                                        cup.round + 1, missing, unsigned(request.engine != 0));
                            }
                        }
                        for (unsigned slot = 0; slot < count; ++slot) {
                            const unsigned rank = driving.RacerPlace(slot);
                            cup.totals[slot] = resultRows[rank - 1].cupPoints;
                        }
                        std::copy_n(resultRows, count, cupRows);
                        std::stable_sort(cupRows, cupRows + count,
                                [](const auto& first, const auto& second) {
                                    // PAL GPVSLeaderboardTotal::ComparePlayers (8085CC84).
                                    if (first.cupPoints != second.cupPoints)
                                        return first.cupPoints > second.cupPoints;
                                    if (first.local != second.local) return first.local;
                                    return first.racePoints > second.racePoints;
                                });
                    } else {
                        resultCount = 0;
                    }
                    for (unsigned i = 0; i < resultCount; ++i) {
                        cupRows[i].rank = i + 1;
                        const auto& row = resultRows[i];
                        RaceLog("results-row rank=%u driver=%u race_points=%u cup_points=%u\n",
                                row.rank, row.driver, row.racePoints, row.cupPoints);
                        RaceLog("results-time rank=%u finish_ms=%u\n", row.rank, row.finishMs);
                    }
                }
                if (!resultCount || !leaderboard.SupportsSequence() || !pause.HasEndMenu())
                    resultPage = ResultPage::Legacy;
#if MKW_PSP_RACE_BENCH
                resultsOpenedAt = sceKernelGetSystemTimeLow();
#endif
            }
            if (resultPage == ResultPage::Legacy) {
                bool leave = resultsWereVisible && (pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE));
#if MKW_PSP_RACE_BENCH
                leave |= benchAutoContinue && sceKernelGetSystemTimeLow() - resultsOpenedAt >= 1500000;
#endif
                if (leave) {
                    RaceLog("results-continue race_ms=%u place=%u buttons=%04x\n",
                            driving.State().finishMs, driving.Place(), pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE));
                    break;
                }
            } else if (resultStage == ResultStage::Table) {
                const auto* rows = resultPage == ResultPage::Race ? resultRows : cupRows;
                // PAL Pages::Leaderboard sets a 600-frame deadline on activation,
                // extending it while any result control is still updating.
                const bool ready = leaderboard.CanAdvance(rows, resultCount, resultPage, resultFrames);
                if (!ready) ++resultTimeout;
                constexpr unsigned LeaderboardActions = PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_START;
                if (ready && ((pressed & LeaderboardActions) || resultFrames >= resultTimeout)) {
                    resultStage = ResultStage::LeavingTable;
                    resultExit = 0;
                }
            } else if (resultStage == ResultStage::LeavingTable) {
                if (++resultExit == RaceLeaderboard::ExitFrames) {
                    if (resultPage == ResultPage::Race) {
                        resultPage = ResultPage::Cup;
                        resultStage = ResultStage::Table;
                        resultFrames = resultExit = 0;
                        resultTimeout = 600;
                        RaceLog("cup-standings-open round=%u\n", cup.round + 1);
                        for (unsigned i = 0; i < resultCount; ++i) {
                            const auto& row = cupRows[i];
                            RaceLog("cup-row rank=%u driver=%u cup_points=%u\n", row.rank, row.driver, row.cupPoints);
                        }
                    } else {
                        resultStage = ResultStage::EndMenu;
                        RaceLog("gp-end-open round=%u final=%u next_enabled=%u\n",
                                cup.round + 1, unsigned(finalRound), unsigned(canAdvance));
                    }
                }
            } else {
                const auto endAction = pause.UpdateEnd(pressed, finalRound, canAdvance);
                if (endAction == RacePause::EndAction::Next) {
                    if (!finalRound) {
                        action = RaceAction::NextRace;
                        RaceLog("gp-next-race from=%u to=%u\n", course.id, MushroomCup[cup.round + 1].id);
                    } else {
                        RaceLog("gp-cup-finished round=%u\n", cup.round + 1);
                        if (lastCourse && !PspHomeExitRequested()) {
                            const auto local = std::find_if(cupRows, cupRows + resultCount,
                                    [](const auto& row) { return row.local; });
                            if (local != cupRows + resultCount) {
                                const auto award = cup.awards.Complete(local->rank, local->cupPoints);
                                if (award) {
                                    RaceLog("gp-award class=%u cup=%u place=%u points=%u trophy=%u rank=%u\n",
                                            request.engine, request.cup, local->rank, local->cupPoints,
                                            unsigned(award->trophy), unsigned(award->rank));
                                    PspSaveCompletedGrandPrix({request.engine, request.cup, cup.round + 1,
                                                               award->trophy, award->rank});
                                } else {
                                    RaceLog("gp-award-incomplete-merit round=%u\n", cup.round + 1);
                                }
                            }
                        }
                    }
                    break;
                }
                if (endAction == RacePause::EndAction::Quit) {
                    RaceLog("gp-end-quit round=%u\n", cup.round + 1);
                    break;
                }
            }
        } else if ((!grandPrix && !wasPaused && (pressed & PSP_CTRL_CIRCLE)) ||
                   (!finished && !pause.Update(pressed, driving.State().stage, driving.RaceTimeMs()))) {
            break;
        }
#else
        if (pressed & PSP_CTRL_CIRCLE) break;
#endif
#if MKW_PSP_NATIVE_DRIVE
#if MKW_PSP_KINOKO
        if (reusePauseVram && pauseOwnsWorkspace != (pause.Active() || results)) {
            pauseOwnsWorkspace = pause.Active() || results;
            const auto start = sceKernelGetSystemTimeLow();
            if (pauseOwnsWorkspace) {
                if (!pause.RestoreBorrowedAtlas()) {
                    RaceLog("pause-edram-atlas-restore-failed\n");
                    break;
                }
            } else {
                const auto copy = [&](uintptr_t target, unsigned offset, unsigned bytes) {
                    if (inPauseWorkspace(target))
                        std::memcpy(reinterpret_cast<void*>(target | 0x40000000u), payload + offset, bytes);
                };
                for (unsigned draw = 0; draw < drawCount; ++draw) {
                    const auto i = drawBatches[draw];
                    const auto& batch = batches[i];
                    if (residentKartVertices[i])
                        copy(residentAddress(residentKartVertices[i]), batch.vertices,
                                (batchMaxIndex[i] + 1u) * sizeof(Vertex));
                    if (residentKartIndices[i])
                        copy(residentAddress(residentKartIndices[i]), batch.indices,
                                batch.count * sizeof(uint16_t));
                }
                for (unsigned i = 0; i < header.textureCount; ++i)
                    copy(reinterpret_cast<uintptr_t>(textureData[i]), textures[i].offset,
                            TextureBytes(textures[i]));
            }
            RaceLog("pause-edram-owner pause=%u us=%u\n", unsigned(pauseOwnsWorkspace),
                    sceKernelGetSystemTimeLow() - start);
        }
#endif
        const auto now = sceKernelGetSystemTimeLow();
#if MKW_PSP_KINOKO
        if (results) {
            accumulated = 0;
            simulationAt = now;
        } else if (wasPaused || pause.Active()) {
            if (trialFrames) trialStart += now - simulationAt;
            accumulated %= StepDenominator;
            simulationAt = now;
            if (!pause.Active()) acceptThrottle = false;
        }
#endif
        accumulated += decltype(accumulated)(std::min<uint32_t>(now - simulationAt, 500000)) * StepNumerator;
        // Retain fractional time but do not let a late frame monopolize the next
        // input poll and render pass with unbounded fixed-step catch-up.
#if MKW_PSP_KINOKO && !MKW_PSP_RACE_BENCH
        const bool overlapPhysics = drawOrderedField;
#else
        constexpr bool overlapPhysics = false;
#endif
        const unsigned maxCatchUpSteps = overlapPhysics ? 2 : 4;
        if (accumulated / StepDenominator > maxCatchUpSteps)
            accumulated = maxCatchUpSteps * StepDenominator + accumulated % StepDenominator;
        simulationAt = now;
        if (validInput && !(input.Buttons & PSP_CTRL_CROSS)) acceptThrottle = true;
        if (!acceptThrottle) input.Buttons &= ~PSP_CTRL_CROSS;
        const auto stepSimulation = [&]() {
            while (accumulated >= StepDenominator) {
#if MKW_PSP_RACE_BENCH
                if (benchGrandPrixRoute || !benchFullRace) {
                    input.Lx = input.Ly = 128;
                    input.Buttons = 0;
                }
                if (benchGrandPrixRoute) {
                    benchRoute.Steer(driving.State(), input);
                } else if (!benchFullRace) {
                    if (driving.State().stage == 2) ++benchRaceStep;
                    if (benchRaceStep >= 60 && benchRaceStep < 400) input.Buttons = PSP_CTRL_CROSS;
                    if (benchWheelSteering == 2) {
                        if (benchRaceStep >= 80 && benchRaceStep < 120) input.Lx = 0;
                        if (benchRaceStep >= 145 && benchRaceStep < 185) input.Lx = 255;
                    } else if (benchWheelSteering) {
                        if (benchRaceStep >= 70 && benchRaceStep < 85)
                            input.Lx = 128 - 39 * benchWheelSteering;
                        if (benchRaceStep >= 85 && benchRaceStep < 120) {
                            input.Lx = 128 + 58 * benchWheelSteering;
                            input.Buttons |= PSP_CTRL_RTRIGGER;
                        }
                    }
                    if (benchSteering) {
                        if (benchRaceStep >= 120 && benchRaceStep < 205) input.Lx = 169;
                        if (benchRaceStep >= 221 && benchRaceStep < 275) input.Lx = 77;
                    }
                }
#endif
#if MKW_PSP_RACE_BENCH && MKW_PSP_KINOKO
                if (benchRoulettePress > 1 && driving.CourseItems().RouletteAge() + 1 == benchRoulettePress) {
                    rouletteHoldLeft = benchRouletteHold;
                    benchRoulettePress = 0;
                }
                if (rouletteHoldLeft) {
                    input.Buttons |= PSP_CTRL_TRIANGLE;
                    --rouletteHoldLeft;
                }
                if (benchUseItems && driving.GrandPrix() && driving.Items() &&
                    driving.RaceTimeMs() >= nextBenchItemUse) {
                    input.Buttons |= PSP_CTRL_TRIANGLE;
                    nextBenchItemUse = driving.RaceTimeMs() + 1502;
                }
                const int remaining = launchHoldAt >= 0 ? driving.CountdownRemaining() : 0;
                const auto stage = driving.State().stage;
                if (launchHoldAt >= 0 && stage < 3) {
                    input.Buttons &= ~PSP_CTRL_CROSS;
                    if (stage != 0 && remaining <= launchHoldAt) input.Buttons |= PSP_CTRL_CROSS;
                }
#endif
                driving.Step(input);
#if MKW_PSP_KINOKO
                lakitu.Step(driving.State(), driving.LakituState(), driving.RaceTimeMs());
                wipe.Step(driving.LakituState().beforeRespawn, driving.RaceTimeMs());
#endif
                ++textureTick;
#if MKW_PSP_RACE_BENCH && MKW_PSP_KINOKO
                if (launchHoldAt >= 0 && stage != 0 && remaining >= -140)
                    driving.LogLaunchFrame(remaining, input.Buttons & PSP_CTRL_CROSS);
#endif
                ++steps;
                accumulated -= StepDenominator;
#if MKW_PSP_RACE_BENCH && MKW_PSP_KINOKO
                if (raceCaptureDue()) break;
#endif
            }
        };
        if (!overlapPhysics) stepSimulation();
        const auto& kart = driving.State();
#if MKW_PSP_KINOKO
        if (!pause.Active() && !results) rearView = input.Buttons & PSP_CTRL_LTRIGGER;
        const auto view = driving.View(rearView);
        const float fov = view.fov;
        Camera camera{view.eye, view.target};
#else
        const float fx = std::sin(kart.cameraHeading), fz = std::cos(kart.cameraHeading);
        const auto& config = driving.Camera();
        const float fov = config.fov + (kart.boost > 0 ? 4.0f : 0.0f);
        const float distance = config.distance * 0.01f;
        const float cameraX = kart.position.x - fx * distance, cameraZ = kart.position.z - fz * distance;
        Camera camera{{cameraX, driving.CameraHeight(cameraX, cameraZ), cameraZ},
                      {kart.position.x, kart.cameraFloor + config.targetHeight * 0.01f, kart.position.z}};
#endif
#else
        if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_CROSS)) {
            if (pressed & PSP_CTRL_LEFT) view = (view + views - 1) % views;
            if (pressed & PSP_CTRL_RIGHT) view = (view + 1) % views;
            if (pressed & PSP_CTRL_CROSS) culled = !culled;
            windowStart = sceKernelGetSystemTimeLow();
            frames = renderTotal = 0;
            Log("change", view, culled, 0, 0, 0, 0, 0);
        }
        auto& camera = cameras[view];
        constexpr float fov = 55.0f;
        ++textureTick;
#endif
        const auto facing = Normalize({camera.target.x - camera.eye.x, camera.target.y - camera.eye.y,
                                       camera.target.z - camera.eye.z});
        const auto side = Normalize(Cross(facing, worldUp));
        const Frustum frustum{camera.eye, facing, side, Cross(side, facing),
                              std::tan(fov * 0.00872664626f)};
        const auto renderStart = sceKernelGetSystemTimeLow();
#if MKW_PSP_NATIVE_DRIVE
        unsigned renderFrame = 0;
        if (tripleBuffer) {
            const unsigned displayedFrame = currentFrame();
            if (displayedFrame == UINT32_MAX) {
                RaceLog("race-triple-buffer-readback-failed\n");
                break;
            }
            for (const unsigned candidate : {0u, FrameBytes, thirdFrameOffset}) {
                if (candidate == displayedFrame || candidate == pendingFrame) continue;
                renderFrame = candidate;
                break;
            }
        }
#endif
#if MKW_PSP_NATIVE_DRIVE
        updateTotal += renderStart - now;
        Plane planes[5];
        GuardPlanes(frustum, planes);
        const WorldFrustum worldFrustum(frustum);
        ClipBuffers clipBuffers;
        uint32_t* sceneTail = sceneList;
        unsigned tailVertices = 0, tailIndices = 0, clipPadding = 0;
        sceGuStart(GU_CALL, sceneList);
        const auto submitStage = [&]() {
            const auto bytes = sceGuFinish();
            if (clipBuffers.vertices > tailVertices)
                sceKernelDcacheWritebackRange(clipped + tailVertices,
                    (clipBuffers.vertices - tailVertices) * sizeof(Vertex));
            if (clipBuffers.indices > tailIndices)
                sceKernelDcacheWritebackRange(visibleIndices + tailIndices,
                    (clipBuffers.indices - tailIndices) * sizeof(uint16_t));
            if (sceneTail == sceneList) sceGuStart(GU_DIRECT, list);
            sceGuCallList(sceneTail);
            return bytes;
        };
#else
        sceGuStart(GU_DIRECT, list);
#endif
#if MKW_PSP_NATIVE_DRIVE
#if MKW_PSP_KINOKO
        const void* itemFramebuffer = tripleBuffer ? reinterpret_cast<void*>(renderFrame) : drawBuffer;
#endif
        if (tripleBuffer)
            sceGuDrawBufferList(FrameFormat, reinterpret_cast<void*>(renderFrame), Stride);
#endif
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuDepthMask(GU_FALSE);
        sceGuClearDepth(0);
        sceGuClearColor(0xffeebf83);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
        sceGumMatrixMode(GU_PROJECTION);
        sceGumLoadIdentity();
        sceGumPerspective(fov, Aspect, 1.0f, 4000.0f);
        sceGumMatrixMode(GU_VIEW);
        sceGumLoadIdentity();
        sceGumLookAt(&camera.eye, &camera.target, &worldUp);
        sceGumMatrixMode(GU_MODEL);
        sceGumLoadIdentity();

        unsigned submitted = 0, triangles = 0, projectedUsed = 0;
#if MKW_PSP_NATIVE_DRIVE && MKW_PSP_RACE_BENCH
        const bool traceTerrainFrame = traceTerrain && frames == 59 && kart.stage == 2 &&
            kart.checkpoint >= 9 && kart.checkpoint <= 11;
        unsigned terrainBatches = 0, terrainInput = 0, terrainSubmitted = 0;
        uint32_t terrainBatchHash = 2166136261u;
#endif
        uint32_t material = UINT32_MAX;
        bool scrollingTexture = false;
#if MKW_PSP_COURSE_ACTORS
        const CourseActors::View actorView{
            frustum.eye, frustum.forward, frustum.right, frustum.up,
            frustum.tanHalfFov * Aspect, frustum.tanHalfFov,
        };
        bool actorOpaquePending = actorPath != nullptr;
        courseActors.BeginFrame();
#endif
#if MKW_PSP_NATIVE_DRIVE
        unsigned modelPart = 0;
        unsigned drawingKart = 0;
#if MKW_PSP_BULLET_BATCH
        unsigned bulletOwner = RaceOrder::MaxRacers;
        if (!results) {
            for (unsigned player = 0; player < RaceOrder::MaxRacers; ++player) {
                if (driving.CourseItems().BulletVisualTick(player)) {
                    if (!bulletLoadAttempted) {
                        bulletLoadAttempted = true;
                        bulletArt = bulletModel.Load();
                        RaceLog("item-bullet-art loaded=%u\n", unsigned(bulletArt));
                    }
                    if (bulletArt) bulletOwner = player;
                    break;
                }
            }
        }
#endif
#if MKW_PSP_KINOKO
        const unsigned driverFrame = driving.DriverFrame();
        const unsigned rivalDriverFrame = rivalSlot ? driving.DriverFrame(1) : 1;
        Batch rivalBounds{};
        const auto& rivalPosition = driving.RivalState().position;
        rivalBounds.center[0] = rivalPosition.x;
        rivalBounds.center[1] = rivalPosition.y;
        rivalBounds.center[2] = rivalPosition.z;
        constexpr float baseRacerRadius = 3.0f;
        const auto racerRadius = [&](unsigned slot) {
            const auto scale = driving.ModelScale(slot);
            return baseRacerRadius * std::max({1.f, scale.x, scale.y, scale.z});
        };
        if (rivalSlot) rivalBounds.radius = racerRadius(1);
        const bool rivalVisible = rivalSlot && frustum.Includes(rivalBounds);
        std::array<unsigned, RaceOrder::MaxRacers> orderedDriverFrames{};
        std::array<bool, RaceOrder::MaxRacers> orderedVisible{};
        unsigned submittedField = 0;
        if (drawOrderedField) {
            orderedDriverFrames[0] = driverFrame;
            orderedVisible[0] = true;
            for (unsigned slot = 1; slot < roster.size(); ++slot) {
                const auto pose = driving.Model(slot);
                Batch bounds{};
                bounds.center[0] = pose.w.x;
                bounds.center[1] = pose.w.y;
                bounds.center[2] = pose.w.z;
                bounds.radius = racerRadius(slot);
                orderedVisible[slot] = frustum.Includes(bounds);
                if (orderedVisible[slot]) orderedDriverFrames[slot] = driving.DriverFrame(slot);
            }
        }
#if MKW_PSP_ITEM_AUDIO
        itemAudio.SetListener(camera.eye, side, facing);
        itemAudio.ReportRendered();
#endif
        const auto& items = driving.CourseItems();
        // Cull once per instance, then reuse its visibility for each material.
        struct VisibleBox {
            const GrandPrixItemBox* box;
            ScePspFVector3 center;
            bool distant, shellReady;
        };
        VisibleBox visibleBoxes[GrandPrixItems::MaxBoxes];
        const float itemSpin = items.Spin();
        unsigned boxCount = 0, distantCount = 0;
        // Use the simpler shell when the projected diameter is at most 12 px.
        const float distantDepth = (3.2f * Height) / (24 * frustum.tanHalfFov);
        const float horizontalTangent = frustum.tanHalfFov * Aspect;
        const float horizontalRadius = itemBoxRadius * std::sqrt(1 + horizontalTangent * horizontalTangent);
        const float verticalRadius = itemBoxRadius * std::sqrt(1 + frustum.tanHalfFov * frustum.tanHalfFov);
        for (const auto& box : items.Boxes()) {
            if (box.respawn) continue;
            const float scale = std::max({box.scale.x, box.scale.y, box.scale.z});
            auto center = box.position;
            center.y += ItemBoxHoverHeight * scale;
            Batch bounds{};
            bounds.center[0] = center.x;
            bounds.center[1] = center.y;
            bounds.center[2] = center.z;
            bounds.radius = 3 * scale;
            if (!frustum.Includes(bounds)) continue;
            const ScePspFVector3 delta{center.x - camera.eye.x, center.y - camera.eye.y,
                                      center.z - camera.eye.z};
            const float boxDepth = Dot(delta, facing);
            const float boundsScale = std::max({std::abs(box.scale.x), std::abs(box.scale.y), std::abs(box.scale.z)});
            if (boxDepth + itemBoxRadius * boundsScale < 1.0f ||
                std::abs(Dot(delta, frustum.up)) > boxDepth * frustum.tanHalfFov + verticalRadius * boundsScale ||
                std::abs(Dot(delta, side)) > boxDepth * horizontalTangent + horizontalRadius * boundsScale)
                continue;
            const bool distant = hasDistantBoxes && boxDepth >= distantDepth * scale;
            visibleBoxes[boxCount++] = {&box, center, distant, false};
            distantCount += distant;
        }
#endif
#endif
#if MKW_PSP_NATIVE_DRIVE
        const unsigned splitDraw = drawCount / 3;
        for (unsigned draw = 0; draw < drawCount; ++draw) {
#if MKW_PSP_RACE_BENCH
            const bool extraSplit = benchFourStages && (draw == drawCount / 6 || draw == drawCount / 2);
#else
            constexpr bool extraSplit = false;
#endif
            if (draw == splitDraw || extraSplit) {
                const auto stageBytes = submitStage();
                // Keep the GE's prefix and the CPU's suffix on separate cache lines.
                sceneTail += ((stageBytes + 63) & ~63u) / sizeof(*sceneList);
                tailVertices = (clipBuffers.vertices + 7) & ~7u;
                tailIndices = (clipBuffers.indices + 31) & ~31u;
                clipPadding += tailVertices - clipBuffers.vertices;
                clipBuffers.vertices = tailVertices;
                clipBuffers.indices = tailIndices;
                sceGuStart(GU_CALL, sceneTail);
            }
            const unsigned i = drawBatches[draw];
#else
        for (unsigned i = 0; i < header.batchCount; ++i) {
#endif
            const auto& batch = batches[i];
            const auto flags = CourseDrawMaterial(batch.material) >> 16;
#if MKW_PSP_COURSE_ACTORS
            if ((flags & Blend) && actorOpaquePending) {
                actorOpaquePending = false;
                if (scrollingTexture) {
                    sceGuTexOffset(0, 0);
                    scrollingTexture = false;
                }
                const unsigned actorTriangles = courseActors.Draw(actorView, false);
                if (actorTriangles) {
                    material = UINT32_MAX;
                    drawingKart = modelPart = 0;
                    triangles += actorTriangles;
                }
            }
#endif
#if MKW_PSP_NATIVE_DRIVE
            unsigned kartOwner = (flags & Kart) ? 1 : 0;
#endif
#if MKW_PSP_KINOKO
            unsigned activeDriverFrame = driverFrame;
            if (drawOrderedField && kartOwner) {
                kartOwner = variants.slots[i];
                const unsigned slot = kartOwner - 1;
                if (!orderedVisible[slot]) continue;
                activeDriverFrame = orderedDriverFrames[slot];
            } else if (rivalSlot && variants.slots[i] == rivalSlot) {
                if (!rivalVisible) continue;
                kartOwner = 2;
                activeDriverFrame = rivalDriverFrame;
            }
            const auto frame = (flags >> DriverFrameShift) & 7;
            if (frame && frame != activeDriverFrame) continue;
#if MKW_PSP_BULLET_BATCH
            if (kartOwner && kartOwner - 1 == bulletOwner) continue;
#endif
            if ((flags & ItemBox) && !boxCount) continue;
            if ((flags & ItemBox) && !(flags & ItemQuestion) &&
                ((flags & ItemFar) ? !distantCount : distantCount == boxCount)) continue;
#endif
            if (culled && !(flags & (Sky | Kart | ItemBox))) {
#if MKW_PSP_NATIVE_DRIVE
                if (!worldFrustum.Includes(worldBounds[i])) continue;
#else
                if (!frustum.Includes(batch)) continue;
#endif
            }
#if MKW_PSP_NATIVE_DRIVE
            const auto part = (flags >> WheelShift) & 7u;
            if (drawingKart != kartOwner || modelPart != part) {
                drawingKart = kartOwner;
                modelPart = part;
                sceGumLoadIdentity();
                if (drawingKart) {
#if MKW_PSP_KINOKO
                    const unsigned player = drawingKart - 1;
                    auto model = part ? driving.Wheel(part - 1, player) : driving.Model(player);
                    sceGumLoadMatrix(&model);
                    if (part) {
                        if (part <= frontWheelCount[player]) {
                            const auto angle = driving.FrontSteer(player);
                            if (angle != 0.f) sceGumRotateY(angle);
                        }
                        sceGumRotateX(driving.WheelSpin(part - 1, player));
                    }
                    // Apply the Wii model scale in part-local axes after tire steering and spin.
                    auto scale = driving.ModelScale(player);
                    if (scale.x != 1.f || scale.y != 1.f || scale.z != 1.f) sceGumScale(&scale);
#else
                    auto position = kart.position;
                    sceGumTranslate(&position);
                    sceGumRotateY(kart.heading);
                    sceGumRotateX(kart.pitch);
                    sceGumRotateZ(kart.bank);
#endif
                }
            }
#endif
            const auto& texture = textures[batch.material & 0xffff];
            const auto* vertices = reinterpret_cast<const Vertex*>(payload + batch.vertices);
            if (texture.flags & TextureSpecular) {
#if MKW_PSP_NATIVE_DRIVE
                const unsigned count = batchMaxIndex[i] + 1;
#else
                const unsigned count = MaxIndex(payload, batch) + 1;
#endif
                SpecularProjection specular;
                std::memcpy(&specular, ScrollFrames(payload, texture), sizeof(specular));
                vertices = ProjectSpecular(vertices, count, projectedUsed, specular, facing);
            }
            if (material != batch.material) {
#if MKW_PSP_NATIVE_DRIVE
                const bool firstMaterial = material == UINT32_MAX;
                const auto changed = (CourseDrawMaterial(material) ^ CourseDrawMaterial(batch.material)) >> 16;
                const bool bindTexture = legacyMaterialState || firstMaterial ||
                    (material & 0xffff) != (batch.material & 0xffff);
                const bool setDepth = legacyMaterialState || firstMaterial;
                const bool setBlend = setDepth || (changed & (Blend | ItemAdditive));
                const bool setAlpha = setDepth || (changed & (Cutout | ItemAdditive));
                const bool setDouble = bindTexture || (changed & DoubleRgb);
#else
                constexpr bool bindTexture = true, setDepth = true, setBlend = true;
                constexpr bool setAlpha = true, setDouble = true;
#endif
                material = batch.material;
#if MKW_PSP_NATIVE_DRIVE && MKW_PSP_RACE_BENCH
                ++materialChanges;
                textureBinds += bindTexture;
                stateUpdates += unsigned(setDepth) + unsigned(setBlend) * 2 + unsigned(setAlpha) +
                    unsigned(setAlpha && (flags & Cutout)) + unsigned(setBlend && (flags & Blend)) +
                    unsigned(setDouble);
#endif
                if (setDepth) sceGuEnable(GU_DEPTH_TEST);
                if (setBlend) sceGuDepthMask((flags & Blend) && !(flags & ItemAdditive));
                if (setAlpha) {
                    if (flags & Cutout) {
                        sceGuEnable(GU_ALPHA_TEST);
                        sceGuAlphaFunc(GU_GEQUAL, flags & ItemAdditive ? 1 : 128, 255);
                    } else sceGuDisable(GU_ALPHA_TEST);
                }
                if (setBlend) {
                    if (flags & Blend) {
                        sceGuEnable(GU_BLEND);
                        if (flags & ItemAdditive)
                            sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xffffffu, 0xffffffu);
                        else
                            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
                    } else sceGuDisable(GU_BLEND);
                }
                if (bindTexture) {
                    const auto& tex = texture;
                    if (tex.flags & TextureScroll) {
                        const auto offset = TextureOffset(ScrollFrames(payload, tex), textureTick);
                        sceGuTexOffset(offset.u, offset.v);
                        scrollingTexture = true;
                    } else if (scrollingTexture) {
                        sceGuTexOffset(0, 0);
                        scrollingTexture = false;
                    }
#if MKW_PSP_NATIVE_DRIVE
                    const unsigned levels = (tex.flags >> 1) & 3u;
                    sceGuTexMode(tex.flags & 1 ? GU_PSM_4444 : GU_PSM_5650, levels, 0, GU_TRUE);
                    auto* pixels = textureData[material & 0xffff];
#if MKW_PSP_KINOKO
                    if (pauseOwnsWorkspace && inPauseWorkspace(reinterpret_cast<uintptr_t>(pixels)))
                        pixels = payload + tex.offset;
#endif
                    for (unsigned mip = 0; mip <= levels; ++mip) {
                        const auto w = tex.width >> mip, h = tex.height >> mip;
                        sceGuTexImage(mip, w, h, w, pixels);
                        pixels += w * h * 2;
                    }
                    const bool road = tex.flags & RoadTexture;
                    sceGuTexLevelMode(GU_TEXTURE_AUTO, road ? -1.0f : 0);
                    const auto minFilter = road ? GU_LINEAR_MIPMAP_LINEAR : GU_LINEAR_MIPMAP_NEAREST;
                    sceGuTexFilter(levels ? minFilter : GU_LINEAR, GU_LINEAR);
#else
                    sceGuTexMode(tex.flags & 1 ? GU_PSM_4444 : GU_PSM_5650, 0, 0, GU_FALSE);
                    sceGuTexImage(0, tex.width, tex.height, tex.width, payload + tex.offset);
#endif
                    sceGuTexWrap(tex.repeatU ? GU_REPEAT : GU_CLAMP, tex.repeatV ? GU_REPEAT : GU_CLAMP);
                    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
                }
                if (setDouble) {
                    if (flags & DoubleRgb) sceGuEnable(GU_FRAGMENT_2X);
                    else sceGuDisable(GU_FRAGMENT_2X);
                }
            }
#if MKW_PSP_NATIVE_DRIVE
#if MKW_PSP_KINOKO
            if (flags & ItemBox) {
                const bool billboard = flags & ItemQuestion;
                if (!billboard) {
                    sceGuEnable(GU_CULL_FACE);
                    sceGuFrontFace(flags & ItemCullFront ? GU_CW : GU_CCW);
                }
                for (unsigned j = 0; j < boxCount; ++j) {
                    auto& instance = visibleBoxes[j];
#if MKW_PSP_HIGH_ITEM_BOX
                    if (highBoxArt && (!instance.distant || distantBoxArt)) continue;
#endif
                    if (!billboard && instance.distant != bool(flags & ItemFar)) continue;
                    if (!billboard && !legacyItemMatrices && instance.shellReady) {
                        sceGumLoadMatrix(&itemShellMatrices[j]);
#if MKW_PSP_RACE_BENCH
                        ++itemMatrixReuses;
#endif
                    } else {
                        const auto& box = *instance.box;
                        sceGumLoadIdentity();
                        sceGumTranslate(&instance.center);
                        if (billboard) {
                            sceGumRotateY(std::atan2(camera.eye.x - box.position.x,
                                                    camera.eye.z - box.position.z));
                        } else {
                            sceGumRotateY(box.yaw + itemSpin);
                            sceGumRotateX(.45f);
                        }
                        sceGumScale(&box.scale);
                        if (!billboard && !legacyItemMatrices) {
                            sceGumStoreMatrix(&itemShellMatrices[j]);
                            instance.shellReady = true;
                        }
#if MKW_PSP_RACE_BENCH
                        if (billboard) ++itemBillboards;
                        else ++itemMatrixBuilds;
#endif
                    }
                    sceGumDrawArray(GU_TRIANGLES, VertexType | GU_INDEX_16BIT,
                                    batch.count, payload + batch.indices, payload + batch.vertices);
                    triangles += batch.count / 3;
                }
                if (!billboard) {
                    sceGuDisable(GU_CULL_FACE);
                    sceGuFrontFace(GU_CCW);
                }
                sceGumLoadIdentity();
                continue;
            }
#endif
            if (!(flags & (Sky | Kart))) {
                const auto drawn = SubmitWorld(batch, batchMaxIndex[i] + 1, payload, vertices,
                                               planes, clipBuffers);
                triangles += drawn;
#if MKW_PSP_RACE_BENCH
                if (traceTerrainFrame) {
                    ++terrainBatches;
                    terrainInput += batch.count / 3;
                    terrainSubmitted += drawn;
                    terrainBatchHash = (terrainBatchHash ^ i) * 16777619u;
                }
#endif
                continue;
            }
#endif
#if MKW_PSP_NATIVE_DRIVE
            const auto primitive = CourseIsKartStrip(batch.material) ? GU_TRIANGLE_STRIP : GU_TRIANGLES;
            triangles += batchTriangleCount[i];
#else
            constexpr auto primitive = GU_TRIANGLES;
            triangles += batch.count / 3;
#endif
            const void* indices = payload + batch.indices;
#if MKW_PSP_KINOKO
            if (residentKartVertices[i] && !(pauseOwnsWorkspace &&
                    inPauseWorkspace(residentAddress(residentKartVertices[i]))))
                vertices = reinterpret_cast<const Vertex*>(residentAddress(residentKartVertices[i]));
            if (residentKartIndices[i] && !(pauseOwnsWorkspace &&
                    inPauseWorkspace(residentAddress(residentKartIndices[i]))))
                indices = reinterpret_cast<const void*>(residentAddress(residentKartIndices[i]));
#endif
            sceGumDrawArray(primitive, VertexType | GU_INDEX_16BIT, batch.count, indices, vertices);
            ++submitted;
#if MKW_PSP_KINOKO
            if (drawOrderedField && kartOwner) submittedField |= 1u << (kartOwner - 1);
#endif
        }
#if MKW_PSP_KINOKO
        if (drawOrderedField && (submittedField & ~renderedField)) {
            renderedField |= submittedField;
            RaceLog("ordered-render-draw current=%03x total=%03x\n", submittedField, renderedField);
        }
#endif
        if (scrollingTexture) sceGuTexOffset(0, 0);
#if MKW_PSP_COURSE_ACTORS
        if (actorPath) {
            if (actorOpaquePending) triangles += courseActors.Draw(actorView, false);
            triangles += courseActors.Draw(actorView, true);
        }
#endif
#if MKW_PSP_NATIVE_DRIVE
#if MKW_PSP_KINOKO
#if MKW_PSP_HIGH_ITEM_BOX
        if (highBoxArt && !results) {
            for (unsigned j = 0; j < boxCount; ++j) {
                auto& instance = visibleBoxes[j];
                if (instance.distant && !distantBoxArt) continue;
                const auto& box = *instance.box;
                auto scale = box.scale;
                ScePspFMatrix4 shell, question;
                sceGumMatrixMode(GU_MODEL);
                sceGumLoadIdentity();
                sceGumTranslate(&instance.center);
                sceGumRotateY(box.yaw + itemSpin);
                sceGumRotateX(.45f);
                sceGumScale(&scale);
                sceGumStoreMatrix(&shell);
                sceGumLoadIdentity();
                sceGumTranslate(&instance.center);
                sceGumRotateY(std::atan2(camera.eye.x - box.position.x, camera.eye.z - box.position.z));
                sceGumScale(&scale);
                sceGumStoreMatrix(&question);
                if (instance.distant) {
                    triangles += distantBox.DrawDistant(shell, question);
                    continue;
                }
                const ScePspFVector3 delta{instance.center.x - camera.eye.x, instance.center.y - camera.eye.y,
                                          instance.center.z - camera.eye.z};
                const float depth = Dot(delta, facing);
                const float radius = itemBoxRadius * std::max({std::abs(scale.x), std::abs(scale.y), std::abs(scale.z)});
                ItemBoxVisual::Model::Scissor rect{0, 0, Width, Height};
                if (depth > radius + 1.f) {
                    const float focal = Height / (2.f * frustum.tanHalfFov);
                    const float xpos = Dot(delta, frustum.right);
                    const float ypos = Dot(delta, frustum.up);
                    const float x = Width * .5f + focal * xpos / depth;
                    const float y = Height * .5f - focal * ypos / depth;
                    const float extent = focal * radius / (depth - radius);
                    const float dx = extent * (1.f + std::abs(xpos) / depth) + 2.f;
                    const float dy = extent * (1.f + std::abs(ypos) / depth) + 2.f;
                    rect = {std::clamp(int(std::floor(x - dx)), 0, int(Width)),
                            std::clamp(int(std::floor(y - dy)), 0, int(Height)),
                            std::clamp(int(std::ceil(x + dx)), 0, int(Width)),
                            std::clamp(int(std::ceil(y + dy)), 0, int(Height))};
                }
                if (rect.left < rect.right && rect.top < rect.bottom)
                    triangles += highBox.Draw(shell, question, frustum.right, frustum.up, rect,
                                              {itemFramebuffer, vram, textureLimit}, items.AnimationTick());
            }
        }
#endif
        if (!results && (bananaArt || shellArt[0] || shellArt[1] || blueArt
#if MKW_PSP_OTHER_ITEM_VISUALS
                         || driving.GrandPrix()
#endif
                         )) {
            std::array<KartItem::Model, 36> itemModels{};
            std::array<BananaVisual::Instance, BananaVisual::MaxInstances> visibleModels{};
            const auto count = items.Models(itemModels);
#if MKW_PSP_OTHER_ITEM_VISUALS
            bombArt.BeginFrame();
            bombBlastArt.BeginFrame();
            fakeBoxArt.BeginFrame();
            cloudArt.BeginFrame();
            for (const auto& pose : std::span(itemModels).first(count)) {
                using Throwables = KartItem::ThrowableRace;
                if (pose.objectId == Throwables::FakeBoxObject) {
                    if (std::exchange(firstItemLoad[0], false)) fakeBoxArt.Load("itemBoxNise.psp");
                    triangles += fakeBoxArt.Draw(pose, frustum.right, frustum.up);
                } else if (pose.objectId == Throwables::BombObject) {
                    if (std::exchange(firstItemLoad[1], false)) bombArt.Load("bomb.psp");
                    triangles += bombArt.Draw(pose, frustum.right, frustum.up);
                } else if (pose.objectId == Throwables::BombBlastVisual) {
                    if (std::exchange(firstItemLoad[2], false)) bombBlastArt.Load("bombCore.psp");
                    triangles += bombBlastArt.Draw(pose, frustum.right, frustum.up, 0, float(pose.animationTick));
                } else if (pose.objectId == 14) {
                    if (std::exchange(firstItemLoad[3], false)) cloudArt.Load("kumo.psp");
                    triangles += cloudArt.Draw(pose, frustum.right, frustum.up, 0, float(pose.animationTick % 30));
                }
            }
#endif
            for (unsigned objectId : {0u, 1u, 2u, 5u}) {
                if (!(objectId == 5 ? blueArt : objectId == 2 ? bananaArt : shellArt[objectId])) continue;
                unsigned visible = 0;
                for (const auto& pose : std::span(itemModels).first(count)) {
                    if (pose.objectId != objectId || visible == visibleModels.size()) continue;
                    Batch bounds{};
                    bounds.center[0] = pose.position.x;
                    bounds.center[1] = pose.position.y;
                    bounds.center[2] = pose.position.z;
                    bounds.radius = (objectId == 5 ? blueModel.Radius() :
                                     objectId == 2 ? bananaModel.Radius() : shellModels[objectId].Radius()) * pose.scale;
                    if (frustum.Includes(bounds))
                        visibleModels[visible++] = {pose.position, pose.right, pose.up, pose.rear, pose.scale};
                }
                const auto models = std::span(visibleModels).first(visible);
                if (objectId == 5) {
                    blueModel.Draw(models, frustum.right, frustum.up, textureLimit, itemFramebuffer, vram);
                    triangles += visible * ShellVisual::BlueModel::TriangleCount;
                } else if (objectId == 2) {
                    const auto drawn = bananaModel.Draw(models, frustum.right, frustum.up,
                                                        textureLimit, itemFramebuffer, vram);
                    triangles += drawn * BananaVisual::BodyVertices / 3;
                } else {
                    shellModels[objectId].Draw(models, frustum.right, frustum.up,
                                              textureLimit, itemFramebuffer, vram);
                    triangles += visible * ShellVisual::BodyCount / 3;
                }
            }
        }
#if MKW_PSP_BULLET_BATCH
        if (bulletOwner < RaceOrder::MaxRacers)
            triangles += bulletModel.Draw(driving.BulletModel(bulletOwner), items.BulletVisualTick(bulletOwner) - 1,
                                          frustum.right, frustum.up);
#endif
#if MKW_PSP_MUSHROOM_FX
        if (!results && boostRingReady && boostSocketTrace) {
            for (unsigned racer = 0; racer < driving.RacerCount(); ++racer) {
                const auto& activation = items.MushroomBoost(racer);
                if (!activation.serial) continue;
                const auto age = activation.Age(items.Tick());
                if (age >= 8) continue;
                KinokoDrive::RacerModelIds ids{};
                if (!driving.RacerModel(racer, ids)) continue;
                const auto model = driving.Model(racer);
                const BoostEffects::Affine placement{{{model.x.x, model.y.x, model.z.x, model.w.x * 100.f},
                                                      {model.x.y, model.y.y, model.z.y, model.w.y * 100.f},
                                                      {model.x.z, model.y.z, model.z.z, model.w.z * 100.f}}};
                for (unsigned instance = 0; instance < 4; ++instance) {
                    const auto socket = boostSockets.Get(ids.vehicle, instance);
                    if (!socket) continue;
                    const auto pose = BoostEffects::Attach(*socket, placement, placement);
                    const ScePspFVector3 center{pose[0][3] * .01f, pose[1][3] * .01f, pose[2][3] * .01f};
                    const auto submitted = boostRing.Draw(age, center, frustum.right, frustum.up);
                    triangles += submitted;
                }
            }
        }
        if (!results && boostRingReady) {
            unsigned turboTriangles = 0;
            items.ForEachBoostTurbo([&](ItemPickup::Vec3 point, unsigned age, const ItemPickup::ParticleVisual& visual) {
                const ScePspFVector3 center{point.x * .01f, point.y * .01f, point.z * .01f};
                Batch bounds{};
                bounds.center[0] = center.x;
                bounds.center[1] = center.y;
                bounds.center[2] = center.z;
                const float width = visual.size[0] * visual.scale[0], height = visual.size[1] * visual.scale[1];
                bounds.radius = .005f * std::hypot(width, height);
                if (frustum.Includes(bounds))
                    turboTriangles += boostRing.DrawTurbo(age, width, height, center, frustum.right, frustum.up);
            });
            triangles += turboTriangles;
            unsigned childTriangles = 0;
            items.ForEachBoostSpark([&](ItemPickup::Vec3 point, unsigned age, unsigned life,
                                       const ItemPickup::ParticleVisual& visual) {
                const ScePspFVector3 center{point.x * .01f, point.y * .01f, point.z * .01f};
                Batch bounds{};
                bounds.center[0] = center.x;
                bounds.center[1] = center.y;
                bounds.center[2] = center.z;
                const float width = visual.size[0] * visual.scale[0], height = visual.size[1] * visual.scale[1];
                bounds.radius = .005f * std::hypot(width, height);
                if (frustum.Includes(bounds))
                    childTriangles += boostRing.DrawChild(age, life, width, height,
                                                         center, frustum.right, frustum.up);
            });
            triangles += childTriangles;
        }
#endif
        if (!results) lakitu.Draw(kart, frustum.right, frustum.up);
#if MKW_PSP_PICKUP_FX
        if (!results && pickupArtLoaded)
            triangles += pickupArt.Draw(items.PickupEffect(), frustum.right, frustum.up,
                [&](ItemPickup::Vec3 point, float radius) {
                    Batch bounds{};
                    bounds.center[0] = point.x * .01f;
                    bounds.center[1] = point.y * .01f;
                    bounds.center[2] = point.z * .01f;
                    bounds.radius = radius;
                    return frustum.Includes(bounds);
                });
#endif
#if MKW_PSP_BLOOPER_BATCH
        KartItem::Model blooperStart, blooperTarget;
        unsigned targetClip = 0;
        const bool drawStart = !results && items.BlooperStartModel(blooperStart);
        const bool drawTarget = !results && request.driver < std::size(PspRaceDriverWeights)
                && items.BlooperTargetModel(PspRaceDriverWeights[request.driver], rearView, frustum.forward,
                                           blooperTarget, targetClip);
        if (drawStart || drawTarget) {
            if (!std::exchange(blooperBodyAttempted, true)) {
                blooperBodyReady = blooperBody.Load("gesso.psp");
                RaceLog("item-blooper-body loaded=%u\n", unsigned(blooperBodyReady));
            }
            if (blooperBodyReady) {
                blooperBody.BeginFrame();
                if (drawStart)
                    triangles += blooperBody.Draw(blooperStart, frustum.right, frustum.up,
                                                 0, float(blooperStart.animationTick));
                if (drawTarget)
                    triangles += blooperBody.Draw(blooperTarget, frustum.right, frustum.up,
                                                 targetClip, float(blooperTarget.animationTick));
            }
        }
        const auto ink = items.BlooperCue(0);
        if (!results && ink.splats && items.Tick() - ink.frame < BlooperInk::Bank::Lifetime) {
            if (!std::exchange(blooperLoadAttempted, true))
                blooperInkReady = blooperInk.Load("blooper-ink.psp");
            if (blooperInkReady) {
                if (lastInkFrame != ink.frame) {
                    blooperInk.Start(ink.splats, ink.emitterSeeds);
                    lastInkFrame = ink.frame;
                }
                blooperInk.Draw(ink.splats, items.Tick() - ink.frame,
                                Height / (2.f * frustum.tanHalfFov), Width, Height);
            }
        }
#endif
        const bool endMenu = results && resultStage == ResultStage::EndMenu;
        if (endMenu) {
            pause.Draw(false, false, true, finalRound, canAdvance);
        } else if (results) {
            pause.Draw(true, !resultCount, false, false, true, resultPage != ResultPage::Legacy);
        }
        if (results && resultCount && !endMenu) {
            leaderboard.Draw(resultPage == ResultPage::Cup ? cupRows : resultRows,
                             resultCount, resultFrames++, resultPage, resultExit);
        } else if (!endMenu) {
            std::array<RaceHud::MapRacer, RaceOrder::MaxRacers - 1> mapRacers{};
            unsigned mapRacerCount = 0;
            if (!results && drawOrderedField) {
                for (unsigned slot = 1; slot < roster.size(); ++slot)
                    mapRacers[mapRacerCount++] = {driving.Position(slot), roster[slot].driver};
            } else if (rivalSlot) {
                mapRacers[mapRacerCount++] = {rivalPosition, unsigned(rivalDriver)};
            }
            hud.Draw(driving.RaceTimeMs(), driving.Lap(), driving.GrandPrix() ? 0 : driving.Items(),
                     kart.position, results,
                     driving.GrandPrix() ? race.driver : 7u, std::span(mapRacers).first(mapRacerCount));
            if (driving.GrandPrix()) hud.DrawGrandPrix(items.HudItem(driving.Items()), driving.Place(), results);
            if (!results) {
                hud.DrawMapStart();
                if (rivalSlot) {
                    const ScePspFVector3 relative{rivalPosition.x - frustum.eye.x, rivalPosition.y - frustum.eye.y,
                                                  rivalPosition.z - frustum.eye.z};
                    const float depth = Dot(relative, frustum.forward);
                    if (depth >= 1) {
                        const float scale = Height / (2 * depth * frustum.tanHalfFov);
                        const float x = Width / 2 + Dot(relative, frustum.right) * scale;
                        const float y = Height / 2 - Dot(relative, frustum.up) * scale;
                        hud.DrawRivalName(unsigned(rivalDriver), x, y, rivalVisible && kart.stage == 2);
                    } else {
                        hud.DrawRivalName(unsigned(rivalDriver), 0, 0, false);
                    }
                }
            }
        }
        if (!results) {
            wipe.Draw(Width, Height);
            if (pause.Active()) pause.Draw();
            else hud.DrawBanner(driving.Banner());
        }
#endif
        submitStage();
        const auto geStart = sceKernelGetSystemTimeLow();
#endif
        sceGuFinish();
#if MKW_PSP_NATIVE_DRIVE
        const auto physicsStart = sceKernelGetSystemTimeLow();
        // This list already owns the frame's vertices and matrices. Advance
        // the next simulation state while the GE is consuming that list.
        if (overlapPhysics) stepSimulation();
        const auto physicsEnd = sceKernelGetSystemTimeLow();
        if (overlapPhysics) updateTotal += physicsEnd - physicsStart;
#endif
        sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
#if MKW_PSP_NATIVE_DRIVE
        geTotal += sceKernelGetSystemTimeLow() - (overlapPhysics ? physicsEnd : geStart);
        clippedTotal += clipBuffers.vertices - clipPadding;
#if MKW_PSP_RACE_BENCH
        reusedIndices += clipBuffers.reusedIndices;
#endif
#endif
        renderTotal += sceKernelGetSystemTimeLow() - renderStart;
        auto displayed = drawBuffer;
#if MKW_PSP_NATIVE_DRIVE
        if (tripleBuffer) {
            if (pendingFrame != UINT32_MAX && currentFrame() != pendingFrame)
                sceDisplayWaitVblankStart();
            if (pendingFrame != UINT32_MAX && currentFrame() != pendingFrame) {
                RaceLog("race-triple-buffer-latch-failed pending=%x front=%x\n",
                        pendingFrame, currentFrame());
                break;
            }
            const auto address = reinterpret_cast<void*>(vram + renderFrame);
            const int queued = sceDisplaySetFrameBuf(address, Stride, FrameFormat,
                    PSP_DISPLAY_SETBUF_NEXTFRAME);
            if (queued < 0) {
                RaceLog("race-triple-buffer-queue-failed status=%08x\n", queued);
                break;
            }
            pendingFrame = renderFrame;
            displayed = reinterpret_cast<void*>(renderFrame);
        } else
#endif
        {
            sceDisplayWaitVblankStart();
            drawBuffer = sceGuSwapBuffers();
        }
#if MKW_PSP_NATIVE_DRIVE
        lastTriangles = triangles;
        ++frames;
        ++total;
#if MKW_PSP_KINOKO
#if MKW_PSP_RACE_BENCH
        if (raceCaptureDue()) {
            const auto tick = captureRaceTicks[captureRaceNext++];
            Capture(tick, true, displayed);
            RaceLog("race-tick-capture tick=%u race_ms=%u checkpoint=%u triangles=%u driver_frame=%u "
                    "drift_steps=%u rival_driver_frame=%u\n",
                    tick, driving.RaceTimeMs(), kart.checkpoint, triangles, driverFrame, kart.driftSteps,
                    rivalDriverFrame);
        }
#endif
        if (captureBanners && displayedBanner.id && displayedBanner.frame >= 12 &&
            displayedBanner.frame < 30 && !(capturedBanners & (1u << displayedBanner.id))) {
            Capture(displayedBanner.id + 2, true, displayed);
            capturedBanners |= 1u << displayedBanner.id;
        }
        displayedBanner = driving.Banner();
        if (captureBanners && results && !(capturedBanners & (1u << 6))) {
            Capture(9, true, displayed);
            capturedBanners |= 1u << 6;
        }
        if (kart.stage == 2 && !pause.Active()) {
            if (!trialFrames) trialStart = sceKernelGetSystemTimeLow();
            ++trialFrames;
        } else if (kart.stage >= 3 && trialFrames && !trialLogged) {
            LogDrive("trial", trialFrames, sceKernelGetSystemTimeLow() - trialStart, 0, 0, kart);
            trialLogged = true;
        }
#endif
        if (total == 1) LogDrive("first-frame", 1, sceKernelGetSystemTimeLow() - loadStarted,
                                 renderTotal, triangles, kart, geTotal, clippedTotal, steps, updateTotal);
        if (frames == 60) {
            const auto sampleAt = sceKernelGetSystemTimeLow();
            LogDrive("sample", frames, sampleAt - windowStart, renderTotal, triangles, kart,
                     geTotal, clippedTotal, steps, updateTotal);
#if MKW_PSP_RACE_BENCH
            if (traceTerrain) {
                RaceLog("material-state frames=%u checkpoint=%u changes=%u texture_binds=%u fixed_updates=%u\n",
                        frames, kart.checkpoint, materialChanges, textureBinds, stateUpdates);
#if MKW_PSP_KINOKO
                RaceLog("item-matrices frames=%u checkpoint=%u built=%u reused=%u billboards=%u\n",
                        frames, kart.checkpoint, itemMatrixBuilds, itemMatrixReuses, itemBillboards);
#endif
            }
#if MKW_PSP_KINOKO
            itemMatrixBuilds = itemMatrixReuses = itemBillboards = 0;
#endif
            materialChanges = textureBinds = stateUpdates = 0;
            if (traceTerrainFrame) {
                const auto& eye = frustum.eye;
                const auto& up = frustum.up;
                RaceLog("terrain-frustum frame=%u checkpoint=%u eye=%.9g,%.9g,%.9g "
                        "forward=%.9g,%.9g,%.9g right=%.9g,%.9g,%.9g up=%.9g,%.9g,%.9g "
                        "tan=%.9g batches=%u input=%u submitted=%u hash=%08x\n",
                        total, kart.checkpoint, eye.x, eye.y, eye.z, facing.x, facing.y, facing.z,
                        side.x, side.y, side.z, up.x, up.y, up.z, frustum.tanHalfFov,
                        terrainBatches, terrainInput, terrainSubmitted, unsigned(terrainBatchHash));
            }
            if (traceIndexReuse)
                RaceLog("clip-index-reuse frames=%u checkpoint=%u reused=%u\n",
                        frames, kart.checkpoint, reusedIndices);
            reusedIndices = 0;
            const auto sampleLogUs = sceKernelGetSystemTimeLow() - sampleAt;
            sampleLogTotal += sampleLogUs;
            sampleLogMax = std::max(sampleLogMax, sampleLogUs);
#endif
            if (capture && captured < 2 && (captured == 0 || std::abs(kart.speed) > 5)) {
                Capture(captured, true, displayed);
                ++captured;
            }
            frames = renderTotal = geTotal = clippedTotal = steps = updateTotal = 0;
            windowStart = sceKernelGetSystemTimeLow();
        }
#if MKW_PSP_RACE_BENCH && MKW_PSP_KINOKO
        if (allowBenchInput && benchFullRace && trialLogged && !benchFinishFlow) break;
#endif
#else
        if (++frames == 120) {
            const auto now = sceKernelGetSystemTimeLow();
            Log("sample", view, culled, frames, now - windowStart, submitted, triangles, renderTotal);
            const unsigned captureBit = 1u << (view * 2 + culled);
            if (capture && !(captured & captureBit)) {
                Capture(view, culled, displayed);
                captured |= captureBit;
            }
            frames = renderTotal = 0;
            windowStart = sceKernelGetSystemTimeLow();
        }
#endif
    }
#if MKW_PSP_NATIVE_DRIVE
    LogDrive("return", frames, sceKernelGetSystemTimeLow() - windowStart,
             renderTotal, lastTriangles, driving.State(), geTotal, clippedTotal, steps, updateTotal);
#if MKW_PSP_RACE_BENCH
    RaceLog("sample-log us=%u max_us=%u\n", sampleLogTotal, sampleLogMax);
#endif
#endif
    sceGuTerm();
    return true;
}

#if MKW_PSP_NATIVE_DRIVE
#if MKW_PSP_QA_DIRECT_COURSE
bool PspDirectCourseQa::Run(const Selection& selection)
{
    GrandPrixSession cup;
    cup.singleRace = true;
    const auto matchesId = [&](const GrandPrixCourse& candidate) { return candidate.id == selection.course; };
    const auto* course = std::find_if(std::begin(MushroomCup), std::end(MushroomCup), matchesId);
    if (course != std::end(MushroomCup)) {
        cup.round = unsigned(course - std::begin(MushroomCup));
    } else {
        course = std::find_if(std::begin(DirectOnlyCourses), std::end(DirectOnlyCourses), matchesId);
        if (course == std::end(DirectOnlyCourses)) {
            std::puts("qa-direct-course unknown-course");
            return false;
        }
    }
    for (const char* path : {course->mesh, course->hud, course->archive, course->rival,
                                 "Race/Common.szs", "pause.ui"
#if MKW_PSP_KART_BANK
                                 , "karts.psp"
#endif
    }) {
        if (!FileAvailable(path)) {
            std::printf("qa-direct-course course-pack-missing path=%s\n", path);
            return false;
        }
    }
    for (const char* path : {"Race/Common.szs", course->archive}) {
        if (!IsPackedPhysicsArchive(path)) {
            std::printf("qa-direct-course invalid-physics-archive path=%s\n", path);
            return false;
        }
    }
    if (!RaceBenchRoute().Load(course->rival)) {
        std::printf("qa-direct-course invalid-rival-route path=%s\n", course->rival);
        return false;
    }
    auto action = RaceAction::ReturnToLicence;
    return RunDrive(selection.race, *course, cup, action);
}
#endif

bool PspRunLuigiDrive(const PspRaceRequest& request)
{
    GrandPrixSession cup;
    for (; !PspHomeExitRequested() && cup.round < std::size(MushroomCup); ++cup.round) {
        auto action = RaceAction::ReturnToLicence;
        if (!RunDrive(request, MushroomCup[cup.round], cup, action)) return false;
        if (action != RaceAction::NextRace) return true;
    }
    return true;
}
#endif

#if !MKW_PSP_NATIVE_DRIVE
int main()
{
    if (!RunPreview()) return 1;
    sceKernelExitGame();
    return 0;
}
#endif
