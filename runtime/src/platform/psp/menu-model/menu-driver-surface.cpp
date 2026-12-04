#include <algorithm>
#include "menu-driver-preview.h"
#include "menu-driver-lights.h"
#include "menu-vehicle-preview.h"
#include <cmath>
#include "../menu-trophy/menu-preview-camera.h"

#include <pspge.h>
#include <pspgu.h>

namespace PspMenuPreview {
namespace {
constexpr unsigned Side = 256;
constexpr unsigned DisplayStride = 512, DisplayWidth = 480, DisplayHeight = 272;
constexpr size_t ColorOffset = 2 * DisplayStride * DisplayHeight * 4;
constexpr size_t DepthOffset = ColorOffset + Side * Side * 4;
constexpr size_t CardOffset = DepthOffset + Side * Side * 2;
constexpr size_t ReflectionOffset = CardOffset + VehiclePreview::CardAtlasWidth * VehiclePreview::CardAtlasHeight * 4;
constexpr unsigned CardColumns = VehiclePreview::CardAtlasWidth / VehiclePreview::CardWidth;
static_assert(VehiclePreview::CardCount % CardColumns == 0);
constexpr size_t ScratchDepthOffset = CardOffset + VehiclePreview::CardCount / CardColumns *
                                      VehiclePreview::CardHeight * VehiclePreview::CardAtlasWidth * 4;
static_assert(ScratchDepthOffset + Side * VehicleGuTarget::ReflectionRows * 2 <= ReflectionOffset);
static_assert(ReflectionOffset + Side * VehicleGuTarget::ReflectionRows * 4 <= 2 * 1024 * 1024);

struct SpriteVertex {
    float u, v;
    uint32_t rgba;
    float x, y, z;
};

void SetMatrix(int mode, const GuMatrix& value)
{
    alignas(16) ScePspFMatrix4 matrix;
    static_assert(sizeof(matrix) == sizeof(value));
    std::memcpy(&matrix, value.columns.data(), sizeof(matrix));
    sceGuSetMatrix(mode, &matrix);
}
void BeginModelSurface(unsigned width, unsigned height)
{
    auto* color = reinterpret_cast<void*>(ColorOffset);
    auto* depth = reinterpret_cast<void*>(DepthOffset);
    sceGuDrawBufferList(GU_PSM_8888, color, Side);
    sceGuDepthBuffer(depth, Side);
    sceGuOffset(2048 - width / 2, 2048 - height / 2);
    sceGuViewport(2048, 2048, width, height);
    sceGuScissor(0, 0, width, height);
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
}

void RestoreMenuSurface(void* menuBuffer)
{
    sceGuDrawBufferList(GU_PSM_8888, menuBuffer, DisplayStride);
    sceGuOffset(2048 - DisplayWidth / 2, 2048 - DisplayHeight / 2);
    sceGuViewport(2048, 2048, DisplayWidth, DisplayHeight);
    sceGuScissor(0, 0, DisplayWidth, DisplayHeight);
    sceGuDisable(GU_STENCIL_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}
} // namespace

template<class Draw>
bool DrawModelSurface(Draw draw,
                       const GuMatrix& model, const GuMatrix& view, const GuMatrix& centeredProjection,
                       void* menuBuffer, float x, float y, float width, float height, uint8_t opacity)
{
    auto* sprite = static_cast<SpriteVertex*>(sceGuGetMemory(2 * sizeof(SpriteVertex)));
    if (!sprite) return false;
    const auto* texels = static_cast<const uint8_t*>(sceGeEdramGetAddr()) + ColorOffset;
    BeginModelSurface(Side, Side);
    SetMatrix(GU_PROJECTION, centeredProjection);
    SetMatrix(GU_VIEW, view);
    SetMatrix(GU_MODEL, model);
    const bool drawn = draw();

    RestoreMenuSurface(menuBuffer);
    if (!drawn) return false;

    const uint32_t rgba = 0xffffffu | uint32_t(opacity) << 24;
    sprite[0] = {0, 0, rgba, x, y, 0};
    sprite[1] = {Side, Side, rgba, x + width, y + height, 0};
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
    sceGuTexImage(0, Side, Side, Side, texels);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFlush();
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                                    GU_TRANSFORM_2D, 2, nullptr, sprite);
    return true;
}
const void* VehiclePreview::CardTexels()
{
    return static_cast<const uint8_t*>(sceGeEdramGetAddr()) + CardOffset;
}

bool VehiclePreview::CacheCard(unsigned slot, const WiiViewMatrix& transform,
                               unsigned captureWidth, unsigned captureHeight, void* menuBuffer) const
{
    constexpr unsigned columns = CardAtlasWidth / CardWidth;
    const float squaredScale = transform[0] * transform[0] + transform[1] * transform[1] +
                               transform[2] * transform[2];
    if (slot >= CardCount || !captureWidth || !captureHeight || !draw_.count ||
        !(squaredScale > 0 && std::isfinite(squaredScale))) return false;
    constexpr float focal = 2.41421356f * 456.0f;
    const auto projection = ConvertWiiProjection({
        focal / captureWidth, 0, 0, 0, 0, focal / captureHeight, 0, 0,
        0, 0, -1.0f / 9999.0f, -10000.0f / 9999.0f, 0, 0, -1, 0,
    });
    constexpr auto view = ConvertWiiView({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -15});
    // Environment coordinates use the card's view-space normals. Undo its
    // uniform model scale before composing the GU normal-to-texture matrix.
    const float normalScale = .5f / std::sqrt(squaredScale);
    const GuMatrix normalToUv{{normalScale * transform[0], -normalScale * transform[4], 0, 0,
                               normalScale * transform[1], -normalScale * transform[5], 0, 0,
                               normalScale * transform[2], -normalScale * transform[6], 0, 0,
                               .5f, .5f, 1, 1}};
    BeginModelSurface(CardWidth, CardHeight);
    SetMatrix(GU_PROJECTION, projection);
    SetMatrix(GU_VIEW, view);
    SetMatrix(GU_MODEL, ConvertWiiView(transform));
    Draw(normalToUv, {ColorOffset, DepthOffset, ReflectionOffset, ScratchDepthOffset, Side, CardWidth, CardHeight});
    RestoreMenuSurface(menuBuffer);
    sceGuCopyImage(GU_PSM_8888, 0, 0, CardWidth, CardHeight, Side,
                  static_cast<uint8_t*>(sceGeEdramGetAddr()) + ColorOffset,
                  (slot % columns) * CardWidth, (slot / columns) * CardHeight,
                  CardAtlasWidth, const_cast<void*>(CardTexels()));
    sceGuTexFlush();
    return true;
}

bool DriverPreview::DrawCharacter(unsigned ticks, bool confirmed, void* menuBuffer)
{
    // MenuDriverModel::Init uses the stand-alone root scale and position.
    constexpr auto model = ConvertWiiView({1.6f, 0, 0, 0, 0, 1.6f, 0, -150, 0, 0, 1.6f, -1000});
    constexpr auto view = ConvertWiiView({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -15});
    constexpr float cotangent = 2.41421356f;
    constexpr float scanHeight = 456;
    constexpr auto centerCrop = ConvertWiiProjection({
        cotangent * scanHeight / Side, 0, 0, 0,
        0, cotangent * scanHeight / Side, 0, 0,
        0, 0, -1.0f / 9999.0f, -10000.0f / 9999.0f,
        0, 0, -1, 0,
    });
    // ModelRendererValuesHolder's single-player Character key places
    // model_set_p at x=-190. The original pane is centered and 256 square.
    constexpr float left = (416.0f - 190.0f * 832.0f / 608.0f - 128.0f) * 480.0f / 832.0f;
    constexpr float top = (228.0f - 128.0f) * 272.0f / 456.0f;
    const unsigned clip = confirmed ? 1 : 0;
    const unsigned frames = Frames(clip);
    const unsigned frame = confirmed ? std::min(ticks, frames - 1) : ticks % frames;
    const auto* lights = DriverLightMaps::PreRace();
    constexpr VehicleGuTarget target{ColorOffset, DepthOffset, ReflectionOffset, ScratchDepthOffset, Side, Side, Side};
    constexpr GuMatrix normalToUv{{.5f,0,0,0, 0,-.5f,0,0, 0,0,0,0, .5f,.5f,1,1}};
    return DrawModelSurface([&] {
        return DrawDriverBase(model_, draw_, clip, frame, lights, &target, &normalToUv);
    }, model, view, centerCrop, menuBuffer,
                             left, top, 256.0f * 480.0f / 832.0f, 256.0f * 272.0f / 456.0f, 255);
}
bool DriverPreview::DrawSeated(VehiclePreview& vehicle, unsigned ticks, bool left, void* menuBuffer)
{
    const auto* clip = vehicle.WaitClip();
    if (!clip) return true;
    constexpr float pi = 3.14159265358979323846f;
    const auto* placement = vehicle.Placement();
    // MenuKartModel::Update advances the yaw counter by frameDelta/12 and
    // transforms the scaled driver seat through the vehicle's rotation.
    const float turn = placement ? float(ticks % 8640) / 12.0f : float(ticks % 720);
    const float yaw = (90.0f + turn) * 2.0f * pi / 720.0f;
    const float sine = std::sin(yaw), cosine = std::cos(yaw);
    constexpr float legacyRiderScale[] = {1.3f, 1.2f, 1.1f};
    const float standY = placement ? -185.0f : -35.0f;
    const float kart = placement ? placement->scale : .6f;
    const float rider = placement ? kart : .6f * legacyRiderScale[vehicle.Vehicle() % 3];
    const float seatY = placement ? placement->seatY * kart : 0.0f;
    const float seatZ = placement ? placement->seatZ * kart : 0.0f;
    const auto kartRoot = ConvertWiiView({kart * cosine, 0, kart * sine, 0,
                                         0, kart, 0, standY,
                                         -kart * sine, 0, kart * cosine, -1000});
    const auto riderRoot = ConvertWiiView({rider * cosine, 0, rider * sine, sine * seatZ,
                                          0, rider, 0, standY + seatY,
                                          -rider * sine, 0, rider * cosine, -1000 + cosine * seatZ});
    const GuMatrix normalToUv{{.5f * cosine, 0, 0, 0, 0, -.5f, 0, 0,
                               .5f * sine, 0, 0, 0, .5f, .5f, 1, 1}};
    constexpr auto view = ConvertWiiView({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -15});
    constexpr float zoom = 2.41421356f * 456.0f / Side;
    constexpr auto projection = ConvertWiiProjection({zoom, 0, 0, 0, 0, zoom, 0, 0,
        0, 0, -1.0f / 9999.0f, -10000.0f / 9999.0f, 0, 0, -1, 0});
    // Single-player vehicle and shared pre-race preview keys from ModelValuesHolder.
    const float anchorX = left ? -200.0f : -105.0f;
    const float anchorY = left ? 60.0f : 45.0f;
    const float x = (416.0f + anchorX * 832.0f / 608.0f - 128.0f) * 480.0f / 832.0f;
    const float y = (228.0f - anchorY - 128.0f) * 272.0f / 456.0f;
    constexpr VehicleGuTarget target{ColorOffset, DepthOffset, ReflectionOffset, ScratchDepthOffset, Side, Side, Side};
    // The authored Character, Vehicle, Drift and Cup pages share these maps.
    const auto* lights = DriverLightMaps::PreRace();
    return DrawModelSurface([&] {
        vehicle.Draw(normalToUv, target);
        SetMatrix(GU_MODEL, riderRoot);
        return DrawPose(clip->matrices, clip->frames, vehicle.Clips().bones, ticks % clip->frames,
                        lights, target, normalToUv);
    }, kartRoot, view, projection, menuBuffer, x, y, 256.0f * 480.0f / 832.0f,
       256.0f * 272.0f / 456.0f, 255);
}
} // namespace PspMenuPreview
