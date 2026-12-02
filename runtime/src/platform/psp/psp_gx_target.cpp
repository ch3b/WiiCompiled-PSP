#include "psp_menu_timing.h"
#include "psp_gx_target.h"
#include "psp_gx_tev_register_copy.h"
#include "psp_framebuffer.h"
#include "runtime_config.h"
#include "efb_ram_encoder.hpp"
#include "memory.h"
#include "recomp_mod_loader.h"

#include <dolphin/types.h>
#include <dolphin/gx/GXPixel.h>
#include <dolphin/gx/GXCull.h>
#include <dolphin/gx/GXFrameBuffer.h>
#include <dolphin/gx/GXTransform.h>
#include <dolphin/gx/GXTexture.h>
#include <dolphin/gx/GXTev.h>
#include <dolphin/gx/GXGeometry.h>
#include <dolphin/gx/GXAurora.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <dolphin/gx/GXManage.h>
#include <cstddef>
#include <cstdio>
#include <cstring>
#if defined(MKW_PSP_BOOT_TRACE)
#include <malloc.h>
#endif
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>

#if defined(MKW_PSP_QA_PERF)
extern "C" int g_gxFrameCount;
#endif

namespace {
constexpr unsigned kWidth = 480, kHeight = 272, kStride = 512;
constexpr unsigned kPixels = kStride * kHeight;
// The first two color pages belong to psp_framebuffer.cpp scanout.
constexpr unsigned kColor = 2 * kPixels * sizeof(uint32_t);
constexpr unsigned kDepth = kColor + kPixels * sizeof(uint32_t);
constexpr unsigned kEnd = kDepth + kPixels * sizeof(uint16_t);
constexpr unsigned kListWords = 64 * 1024;
alignas(64) uint32_t commands[kListWords];
bool ready = false;
bool listOpen = false;
#if defined(MKW_PSP_BOOT_TRACE)
unsigned displayDraws = 0;
unsigned fullScreenDraw = 0;
uint32_t fullScreenColor = 0;
unsigned displayCopies = 0;
#endif
PspGx::TextureView texture{};
bool manualTextureScale = false;
unsigned tevStages = 1;
PspGxTevRegisterCopy tevRegisterCopy;
GXTevMode tevMode = GX_MODULATE;
bool tevRasterAlpha = false;
bool tevAlphaPassThrough = true;
unsigned tevTexture = GX_TEXMAP0;
bool tevKonstModulate = false;
bool tevKonstSubtract = false;
bool tevColorPassThrough = true;
bool tevColorSubtractDouble = false;
unsigned tevKonstSelection = GX_TEV_KCSEL_1;
std::array<GXColor, 4> tevKonstColors{};
unsigned tevKnownKonstColors = 0;
#if defined(MKW_PSP_QA_PERF)
struct TevTraceStage {
    uint16_t inputs = 0xffff;
    uint8_t operation = 0xff;
    uint8_t preset = 0xff;
    uint8_t constant = 0xff;
    uint8_t coord = 0xff;
    uint16_t map = 0xffff;
};
std::array<TevTraceStage, 4> tevTraceStages{};
std::array<GXColor, 4> tevTraceConstants{};
#endif
bool biasS = false, biasT = false;
GXZTexOp zTextureOperation = GX_ZT_DISABLE;
GXTexFmt zTextureFormat = GX_TF_Z24X8;
uint32_t zTextureBias = 0;
unsigned lineWidth = 6, pointSize = 6;
GXTexOffset lineOffset = GX_TO_ZERO, pointOffset = GX_TO_ZERO;
bool lineTextureOffset = false, pointTextureOffset = false;
constexpr float primitiveOffsets[] = {0, 0.0625f, 0.125f, 0.25f, 0.5f, 1, 1, 1};
// Zero selects automatic scaling from the active texture.
unsigned textureScaleS = 0, textureScaleT = 0;
struct DrawVertex { float s, t; uint32_t rgba; float x, y, z; };

struct RasterState {
    bool depthTest = true, depthWrite = true, earlyDepth = false;
    GXCompare depthCompare = GX_LEQUAL;
    GXBlendMode blend = GX_BM_NONE;
    GXBlendFactor source = GX_BL_ONE, destination = GX_BL_ZERO;
    GXLogicOp logic = GX_LO_COPY;
    GXCullMode cull = GX_CULL_NONE;
    bool colorWrite = true, alphaWrite = true, dither = false;
    GXPixelFmt pixelFormat = GX_PF_RGB8_Z24;
    bool forceAlpha = false;
    unsigned destinationAlpha = 0;
    GXCompare alphaCompare = GX_ALWAYS;
    unsigned alphaReference = 0;
#if defined(MKW_PSP_QA_PERF)
    bool operator==(const RasterState&) const = default;
#endif
};
RasterState raster;
#if defined(MKW_PSP_QA_PERF)
bool rasterStateApplied;
#endif
struct Rect { int64_t x, y, width, height; };
Rect scissor{0, 0, 640, 480};
Rect copySource{0, 0, 640, 480};
std::array<u16, 4> boundingBox{1023, 0, 1023, 0};
int32_t scissorOffsetX = 0, scissorOffsetY = 0;
uint32_t copyClearColor = 0xff000000u;
unsigned copyClearDepth = 65535;
GXFBClamp displayClamp = static_cast<GXFBClamp>(GX_CLAMP_TOP | GX_CLAMP_BOTTOM);
std::array<uint8_t, 7> copyFilter{};
bool filterDisplay = false;
unsigned displayField = 0;
GXGamma displayGamma = GX_GM_1_0;
std::array<unsigned, 256> displayGammaTable{};

struct ScreenRect { int left, top, right, bottom; };
ScreenRect ToScreen(Rect rect)
{
    const auto x = [](int64_t value) { return std::clamp<int64_t>(value, 0, 640); };
    const auto y = [](int64_t value) { return std::clamp<int64_t>(value, 0, 480); };
    return {int(x(rect.x) * kWidth / 640), int(y(rect.y) * kHeight / 480),
            int((x(rect.x + rect.width) * kWidth + 639) / 640),
            int((y(rect.y + rect.height) * kHeight + 479) / 480)};
}
std::array<uint32_t, 256> bp = [] {
    std::array<uint32_t, 256> registers{};
    registers[0x41] = (GX_LO_COPY << 12) | (GX_BL_ONE << 8) | (1u << 4) | (1u << 3);
    return registers;
}();
uint32_t bpMask = 0xffffff;

void SetPeModeBits(uint32_t mask, uint32_t value)
{
    bp[0x41] = (bp[0x41] & ~mask) | (value & mask);
}

int Compare(GXCompare value)
{
    constexpr int map[] = {GU_NEVER, GU_LESS, GU_EQUAL, GU_LEQUAL, GU_GREATER,
                           GU_NOTEQUAL, GU_GEQUAL, GU_ALWAYS};
    return map[static_cast<unsigned>(value) & 7];
}

int BlendFactor(GXBlendFactor factor)
{
    constexpr int map[] = {GU_FIX, GU_FIX, GU_OTHER_COLOR, GU_ONE_MINUS_OTHER_COLOR,
                           GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, GU_DST_ALPHA, GU_ONE_MINUS_DST_ALPHA};
    return map[static_cast<unsigned>(factor) & 7];
}

void Toggle(int flag, bool enabled)
{
    if (enabled) sceGuEnable(flag);
    else sceGuDisable(flag);
}

void ApplyRasterState(bool depthOnly)
{
    Toggle(GU_DEPTH_TEST, raster.depthTest || raster.depthWrite);
    sceGuDepthFunc(raster.depthTest ? Compare(raster.depthCompare) : GU_ALWAYS);
    sceGuDepthMask(raster.depthWrite ? GU_FALSE : GU_TRUE);
    Toggle(GU_CULL_FACE, raster.cull == GX_CULL_FRONT || raster.cull == GX_CULL_BACK);
    // Submitted 2D vertices use top-down framebuffer coordinates.
    sceGuFrontFace(raster.cull == GX_CULL_FRONT ? GU_CCW : GU_CW);
    Toggle(GU_DITHER, raster.dither);
    const bool colorWrite = raster.colorWrite && raster.pixelFormat != GX_PF_Z24;
    const bool alphaWrite = raster.alphaWrite && raster.pixelFormat == GX_PF_RGBA6_Z24;
    const bool forceAlpha = alphaWrite && raster.forceAlpha;
    sceGuPixelMask(depthOnly ? 0xffffffffu :
                   (colorWrite ? 0 : 0x00ffffffu) | (alphaWrite ? 0 : 0xff000000u));
    // The PSP's 8888 framebuffer shares stencil storage with destination alpha.
    // Replacing it on a passing fragment preserves the source alpha for blending.
    Toggle(GU_STENCIL_TEST, forceAlpha && !depthOnly);
    if (forceAlpha) {
        sceGuStencilFunc(GU_ALWAYS, raster.destinationAlpha, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
    }
    Toggle(GU_ALPHA_TEST, !depthOnly && raster.alphaCompare != GX_ALWAYS);
    sceGuAlphaFunc(Compare(raster.alphaCompare), raster.alphaReference, 255);
    Toggle(GU_COLOR_LOGIC_OP, raster.blend == GX_BM_LOGIC);
    if (raster.blend == GX_BM_LOGIC) sceGuLogicalOp(raster.logic);
    Toggle(GU_BLEND, raster.blend == GX_BM_BLEND || raster.blend == GX_BM_SUBTRACT);
    if (raster.blend == GX_BM_SUBTRACT) {
        sceGuBlendFunc(GU_REVERSE_SUBTRACT, GU_FIX, GU_FIX, 0xffffff, 0xffffff);
    } else if (raster.blend == GX_BM_BLEND) {
        sceGuBlendFunc(GU_ADD, BlendFactor(raster.source), BlendFactor(raster.destination),
                       raster.source == GX_BL_ONE ? 0xffffff : 0,
                       raster.destination == GX_BL_ONE ? 0xffffff : 0);
    }
}

bool AlphaMatches(GXCompare compare, unsigned value, unsigned reference)
{
    switch (compare) {
    case GX_NEVER: return false;
    case GX_LESS: return value < reference;
    case GX_EQUAL: return value == reference;
    case GX_LEQUAL: return value <= reference;
    case GX_GREATER: return value > reference;
    case GX_NEQUAL: return value != reference;
    case GX_GEQUAL: return value >= reference;
    case GX_ALWAYS: return true;
    }
    return false;
}

bool Finish()
{
    if (!listOpen) return true;
    PSP_TIME_SCOPE(gpuWait);
    sceGuFinish();
    listOpen = false;
    return sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE) >= 0;
}

bool Start(size_t drawBytes = 0)
{
    // Reserve space for GE state, the inline vertices, and the list terminator.
    // sceGuCheckList reports the actual byte cursor, including inline data.
    if (listOpen && drawBytes) {
        const int used = sceGuCheckList();
        if (used >= 0 && size_t(used) + drawBytes + 4096 <= sizeof(commands)) return true;
    }
    if (!Finish()) return false;
    const bool first = !ready;
    if (first) {
        if (sceGeEdramGetSize() < kEnd || sceGuInit() < 0) return false;
        ready = true;
    }
    if (sceGuStart(GU_DIRECT, commands) < 0) return false;
    listOpen = true;
#if defined(MKW_PSP_QA_PERF)
    rasterStateApplied = false;
#endif
    sceGuDrawBuffer(GU_PSM_8888, reinterpret_cast<void*>(kColor), kStride);
    sceGuDepthBuffer(reinterpret_cast<void*>(kDepth), kStride);
    sceGuOffset(2048 - kWidth / 2, 2048 - kHeight / 2);
    sceGuViewport(2048, 2048, kWidth, kHeight);
    sceGuScissor(0, 0, kWidth, kHeight);
    sceGuEnable(GU_SCISSOR_TEST);
    if (first) {
        sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
        sceGuClearColor(0xff000000u);
        sceGuClearStencil(255);
        sceGuClearDepth(65535);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    }
    return true;
}

bool UseDrawBatch()
{
#if defined(MKW_PSP_QA_PERF) && !defined(MKW_PSP_BOOT_TRACE)
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-batch-gx", "rb");
        if (marker) std::fclose(marker);
        return marker != nullptr;
    }();
    return enabled;
#else
    return false;
#endif
}

#if defined(MKW_PSP_QA_PERF)
struct RaceDrawStats {
    unsigned draws, depthColors, fullBlack, clears, textureCopies;
    unsigned beforeBlack, blackAlpha, blackBlend, neutralRgbDraws, depthProbeDraws;
    unsigned colorDraws, texturedColorDraws, visibleColorBounds;
    unsigned colorMasked, depthFormat, alphaRejected;
};
RaceDrawStats raceDrawStats{};

bool TraceRaceDraw()
{
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-race-gx", "rb");
        if (marker) std::fclose(marker);
        return marker != nullptr;
    }();
    return enabled && g_gxFrameCount >= 588;
}

bool ProbeRaceVertexRgb()
{
    if (g_gxFrameCount < 588) return false;
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-race-neutral-vertex-rgb", "rb");
        if (marker) std::fclose(marker);
        return marker != nullptr;
    }();
    return enabled;
}

bool ProbeRaceDepthCompare()
{
    if (g_gxFrameCount < 588) return false;
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-race-probe-depth-compare", "rb");
        if (marker) std::fclose(marker);
        return marker != nullptr;
    }();
    return enabled;
}

bool SampleRaceTarget(int frame = g_gxFrameCount)
{
    return frame >= 588 && (frame < 596 || frame % 15 == 0);
}

unsigned CountColorSamples(const uint32_t* color, ScreenRect area = {0, 0, kWidth, kHeight})
{
    unsigned colored = 0;
    for (int y = area.top + std::min(4, (area.bottom - area.top) / 2); y < area.bottom; y += 8)
        for (int x = area.left + std::min(4, (area.right - area.left) / 2); x < area.right; x += 8)
            colored += (color[y * kStride + x] & 0xffffffu) != 0;
    return colored;
}

unsigned CountBrightSamples(const uint32_t* color, int width, int height, int stride)
{
    unsigned bright = 0;
    for (int y = 4; y < height; y += 8)
        for (int x = 4; x < width; x += 8)
            bright += (color[y * stride + x] & 0xf0f0f0u) == 0xf0f0f0u;
    return bright;
}

void ReportRaceDraw(const uint32_t* color, const uint16_t* depth, uint32_t address,
                    unsigned width, unsigned height, unsigned field)
{
    unsigned depthWritten = 0;
    for (unsigned y = 4; y < kHeight; y += 8) {
        for (unsigned x = 4; x < kWidth; x += 8) {
            const auto index = y * kStride + x;
            depthWritten += depth[index] != copyClearDepth;
        }
    }
    char line[320];
    std::snprintf(line, sizeof(line),
                  "[psp race gx] frame=%d color_samples=%u depth_samples=%u draws=%u depth_color=%u "
                  "black_quads=%u before_black=%u black_alpha=%u black_blend=%u clears=%u tex_copies=%u "
                  "neutral_rgb_draws=%u depth_probe_draws=%u xfb=%08x size=%ux%u field=%u\n",
                  g_gxFrameCount, CountColorSamples(color), depthWritten, raceDrawStats.draws,
                  raceDrawStats.depthColors, raceDrawStats.fullBlack, raceDrawStats.beforeBlack,
                  raceDrawStats.blackAlpha, raceDrawStats.blackBlend, raceDrawStats.clears, raceDrawStats.textureCopies,
                  raceDrawStats.neutralRgbDraws, raceDrawStats.depthProbeDraws, address, width, height, field);
    std::fputs(line, stderr);
}
#endif

unsigned Channel(uint32_t pixel, unsigned shift) { return (pixel >> shift) & 255; }

uint8_t Luma(uint32_t pixel)
{
    return 16 + ((66 * Channel(pixel, 0) + 129 * Channel(pixel, 8)
                  + 25 * Channel(pixel, 16) + 128) >> 8);
}

uint32_t ApplyDisplayGamma(uint32_t pixel)
{
    return displayGammaTable[Channel(pixel, 0)] |
           (displayGammaTable[Channel(pixel, 8)] << 8) |
           (displayGammaTable[Channel(pixel, 16)] << 16);
}

void WritePair(uint8_t* output, uint32_t left, uint32_t right)
{
    const int r = (Channel(left, 0) + Channel(right, 0)) / 2;
    const int g = (Channel(left, 8) + Channel(right, 8)) / 2;
    const int b = (Channel(left, 16) + Channel(right, 16)) / 2;
    output[0] = Luma(left);
    output[1] = 128 + ((-38*r - 74*g + 112*b + 128) >> 8);
    output[2] = Luma(right);
    output[3] = 128 + ((112*r - 94*g - 18*b + 128) >> 8);
}
}

// GX HLE calls this before emitting draw commands. PSP's render target
// persists across command lists and is initialized on the first submission.
void EnsureAuroraFrameActive()
{
    if (!ready && !PspGx::Clear(0xff000000u))
        throw std::runtime_error("Cannot initialize the PSP GX render target");
}

extern "C" void GXDrawDone()
{
    const bool synced = listOpen ? Finish() :
        !ready || sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE) >= 0;
    if (!synced)
        throw std::runtime_error("PSP GX draw synchronization failed");
}

extern "C" void GXPixModeSync() { GXDrawDone(); }

extern "C" void GXSetZMode(GXBool compare, GXCompare function, GXBool update)
{
    raster.depthTest = compare != 0;
    raster.depthCompare = function;
    raster.depthWrite = update != 0;
}

extern "C" void GXSetBlendMode(GXBlendMode mode, GXBlendFactor source,
                                GXBlendFactor destination, GXLogicOp logic)
{
    raster.blend = mode;
    raster.source = source;
    raster.destination = destination;
    raster.logic = logic;
    const uint32_t blendBits = mode == GX_BM_BLEND ? 1 :
        mode == GX_BM_LOGIC ? 2 : mode == GX_BM_SUBTRACT ? 0x801 : 0;
    SetPeModeBits(0xffe3u, (uint32_t(logic) << 12) | (uint32_t(source) << 8) |
                 (uint32_t(destination) << 5) | blendBits);
}

extern "C" void GXSetCullMode(GXCullMode mode) { raster.cull = mode; }
extern "C" void GXSetColorUpdate(GXBool enabled)
{
    raster.colorWrite = enabled != 0;
    SetPeModeBits(1u << 3, uint32_t(raster.colorWrite) << 3);
}
extern "C" void GXSetAlphaUpdate(GXBool enabled)
{
    raster.alphaWrite = enabled != 0;
    SetPeModeBits(1u << 4, uint32_t(raster.alphaWrite) << 4);
}
extern "C" void GXSetDither(GXBool enabled)
{
    raster.dither = enabled != 0;
    SetPeModeBits(1u << 2, uint32_t(raster.dither) << 2);
}

extern "C" void GXSetAlphaCompare(GXCompare c0, u8 r0, GXAlphaOp op, GXCompare c1, u8 r1)
{
    if ((op == GX_AOP_AND && c1 == GX_ALWAYS) ||
        (op == GX_AOP_OR && c1 == GX_NEVER)) {
        raster.alphaCompare = c0;
        raster.alphaReference = r0;
        return;
    }
    constexpr unsigned levels = 256;
    unsigned count = 0, first = levels, last = 0, rejected = 0;
    // Each comparison can change truth value only at its reference or the
    // next value. Evaluate the combined predicate once per constant interval.
    std::array<unsigned, 4> edges{r0, unsigned(r0) + 1, r1, unsigned(r1) + 1};
    std::sort(edges.begin(), edges.end());
    unsigned begin = 0;
    const auto accumulate = [&](unsigned end) {
        if (begin == end) return;
        const bool a = AlphaMatches(c0, begin, r0), b = AlphaMatches(c1, begin, r1);
        bool pass = false;
        switch (op) {
        case GX_AOP_AND: pass = a && b; break;
        case GX_AOP_OR: pass = a || b; break;
        case GX_AOP_XOR: pass = a != b; break;
        case GX_AOP_XNOR: pass = a == b; break;
        default: break;
        }
        if (pass) {
            count += end - begin;
            first = std::min(first, begin);
            last = end - 1;
        } else {
            rejected = end - 1;
        }
        begin = end;
    };
    for (const auto edge : edges) accumulate(edge);
    accumulate(levels);
    raster.alphaCompare = GX_ALWAYS;
    raster.alphaReference = 0;
    if (!count) raster.alphaCompare = GX_NEVER;
    else if (count == levels) return;
    else if (count == 1) {
        raster.alphaCompare = GX_EQUAL;
        raster.alphaReference = first;
    } else if (count == levels - 1) {
        raster.alphaCompare = GX_NEQUAL;
        raster.alphaReference = rejected;
    } else if (first == 0 && count == last + 1) {
        raster.alphaCompare = GX_LEQUAL;
        raster.alphaReference = last;
    } else if (last == 255 && count == 256 - first) {
        raster.alphaCompare = GX_GEQUAL;
        raster.alphaReference = first;
    }
    // Dual-sided intervals require a separate raster path.
}

extern "C" void GXSetZCompLoc(GXBool beforeTexture)
{
    raster.earlyDepth = beforeTexture != GX_FALSE;
}

extern "C" void GXSetPixelFmt(GXPixelFmt format, GXZFmt16)
{
    raster.pixelFormat = format;
}

extern "C" void GXSetDstAlpha(GXBool enabled, u8 alpha)
{
    raster.forceAlpha = enabled != GX_FALSE;
    raster.destinationAlpha = alpha;
}

extern "C" void GXSetScissor(u32 x, u32 y, u32 width, u32 height)
{
    scissor = {x, y, width, height};
}

extern "C" void GXSetScissorBoxOffset(s32 x, s32 y)
{
    scissorOffsetX = x;
    scissorOffsetY = y;
}

extern "C" void GXSetDispCopySrc(u16 x, u16 y, u16 width, u16 height)
{
    copySource = {x, y, width, height};
}

extern "C" void GXSetDispCopyFrame2Field(u32 mode)
{
    displayField = mode & 3;
}

extern "C" void GXSetCopyClamp(GXFBClamp clamp)
{
    displayClamp = static_cast<GXFBClamp>(static_cast<unsigned>(clamp) & 3);
}

extern "C" void GXSetCopyFilter(GXBool, u8 [12][2], GXBool vertical, u8 coefficients[7])
{
    filterDisplay = vertical && coefficients;
    if (filterDisplay)
        for (unsigned i = 0; i < copyFilter.size(); ++i)
            copyFilter[i] = coefficients[i] & 63;
}

extern "C" void GXSetDispCopyGamma(GXGamma gamma)
{
    if (gamma != GX_GM_1_7 && gamma != GX_GM_2_2) gamma = GX_GM_1_0;
    if (gamma == displayGamma) return;
    displayGamma = gamma;
    if (gamma == GX_GM_1_0) return;

    const float exponent = gamma == GX_GM_1_7 ? 1.0f / 1.7f : 1.0f / 2.2f;
    for (unsigned i = 0; i < displayGammaTable.size(); ++i)
        displayGammaTable[i] = static_cast<unsigned>(255.0f * std::pow(i / 255.0f, exponent) + 0.5f);
}

extern "C" void GXSetCopyClear(GXColor color, u32 depth)
{
    copyClearColor = uint32_t(color.r) | (uint32_t(color.g) << 8) |
                     (uint32_t(color.b) << 16) | (uint32_t(color.a) << 24);
    copyClearDepth = (depth & 0xffffff) >> 8;
}

extern "C" void __GXSetSUTexRegs()
{
    if (!manualTextureScale) {
        textureScaleS = 0;
        textureScaleT = 0;
    }
}

extern "C" void GXSetTexCoordScaleManually(GXTexCoordID coord, GXBool enable, u16 s, u16 t)
{
    if (coord != GX_TEXCOORD0) return;
    manualTextureScale = enable != GX_FALSE;
    if (manualTextureScale) {
        textureScaleS = s ? s : 65536;
        textureScaleT = t ? t : 65536;
    } else {
        __GXSetSUTexRegs();
    }
}

extern "C" void GXSetNumTevStages(u8 count) { tevStages = count; }

extern "C" void GXSetTevOp(GXTevStageID stage, GXTevMode mode)
{
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(stage) < tevTraceStages.size()) tevTraceStages[stage].preset = mode;
#endif
    if (stage == GX_TEVSTAGE0) {
        tevRegisterCopy.Preset();
        tevMode = mode;
        tevKonstModulate = false;
        tevKonstSubtract = false;
        tevColorPassThrough = true;
        tevColorSubtractDouble = false;
        tevRasterAlpha = mode == GX_DECAL || mode == GX_PASSCLR;
        tevAlphaPassThrough = true;
    }
}

extern "C" void GXSetTevColorIn(GXTevStageID stage, GXTevColorArg a, GXTevColorArg b,
                                GXTevColorArg c, GXTevColorArg d)
{
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(stage) < tevTraceStages.size()) {
        tevTraceStages[stage].inputs = (unsigned(a) << 12) | (unsigned(b) << 8) |
                                      (unsigned(c) << 4) | unsigned(d);
        tevTraceStages[stage].preset = 0xff;
    }
#endif
    if (stage != GX_TEVSTAGE0) return;
    tevRegisterCopy.ColorInput(a, b, c, d);
    tevKonstModulate = a == GX_CC_ZERO && b == GX_CC_TEXC &&
                       c == GX_CC_KONST && d == GX_CC_ZERO;
    tevKonstSubtract = a == GX_CC_KONST && b == GX_CC_ZERO &&
                       c == GX_CC_ZERO && d == GX_CC_TEXC;
    // The PSP fixed-function unit covers the common single-stage formulas.
    if (a == GX_CC_ZERO && b == GX_CC_ZERO && d == GX_CC_TEXC) tevMode = GX_REPLACE;
    else if (a == GX_CC_ZERO && b == GX_CC_ZERO && d == GX_CC_RASC) tevMode = GX_PASSCLR;
    else if (a == GX_CC_RASC && b == GX_CC_TEXC && c == GX_CC_TEXA && d == GX_CC_ZERO) tevMode = GX_DECAL;
    else tevMode = GX_MODULATE;
}

// GX reset and material setup both use these entry points. The GU combines
// color and alpha in a single stage and cannot apply arbitrary TEV formulas.
extern "C" void GXSetTevAlphaIn(GXTevStageID stage, GXTevAlphaArg a, GXTevAlphaArg b,
                                GXTevAlphaArg c, GXTevAlphaArg d)
{
    if (stage == GX_TEVSTAGE0) {
        tevRegisterCopy.AlphaInput(a, b, c, d);
        tevRasterAlpha = a == GX_CA_ZERO && b == GX_CA_ZERO && d == GX_CA_RASA;
    }
}
extern "C" void GXSetTevColorOp(GXTevStageID stage, GXTevOp op, GXTevBias bias,
                                GXTevScale scale, GXBool clamp, GXTevRegID output)
{
    if (stage == GX_TEVSTAGE0) {
        tevRegisterCopy.ColorOutput(op, bias, scale, clamp, output);
        tevColorPassThrough = op == GX_TEV_ADD && bias == GX_TB_ZERO &&
                              scale == GX_CS_SCALE_1 && output == GX_TEVPREV;
        tevColorSubtractDouble = op == GX_TEV_SUB && bias == GX_TB_ZERO &&
                                 scale == GX_CS_SCALE_2 && clamp && output == GX_TEVPREV;
    }
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(stage) < tevTraceStages.size())
        tevTraceStages[stage].operation = (unsigned(op) << 6) | (unsigned(bias) << 4) |
                                         (unsigned(scale) << 2) | unsigned(output);
#endif
}
extern "C" void GXSetTevAlphaOp(GXTevStageID stage, GXTevOp op, GXTevBias bias,
                                GXTevScale scale, GXBool clamp, GXTevRegID output)
{
    if (stage == GX_TEVSTAGE0) {
        tevRegisterCopy.AlphaOutput(op, bias, scale, clamp, output);
        tevAlphaPassThrough = op == GX_TEV_ADD && bias == GX_TB_ZERO &&
                              scale == GX_CS_SCALE_1 && output == GX_TEVPREV;
    }
}
extern "C" void GXSetTevColor(GXTevRegID reg, GXColor color)
{
    tevRegisterCopy.SetRegister(reg, color.r, color.g, color.b, color.a);
}
extern "C" void GXSetTevColorS10(GXTevRegID reg, GXColorS10 color)
{
    tevRegisterCopy.SetRegister(reg, color.r, color.g, color.b, color.a);
}
extern "C" void GXSetTevKColor(GXTevKColorID index, GXColor color)
{
    if (unsigned(index) < tevKonstColors.size()) {
        tevKonstColors[index] = color;
        tevKnownKonstColors |= 1u << unsigned(index);
    }
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(index) < tevTraceConstants.size()) tevTraceConstants[index] = color;
#endif
}
extern "C" void GXSetTevKColorSel(GXTevStageID stage, GXTevKColorSel selection)
{
    if (stage == GX_TEVSTAGE0) tevKonstSelection = selection;
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(stage) < tevTraceStages.size()) tevTraceStages[stage].constant = selection;
#endif
}
extern "C" void GXSetTevKAlphaSel(GXTevStageID, GXTevKAlphaSel) {}
extern "C" void GXSetTevSwapMode(GXTevStageID, GXTevSwapSel, GXTevSwapSel) {}
extern "C" void GXSetTevSwapModeTable(GXTevSwapSel, GXTevColorChan, GXTevColorChan, GXTevColorChan, GXTevColorChan) {}

extern "C" void GXSetTevOrder(GXTevStageID stage, GXTexCoordID coord, GXTexMapID map, GXChannelID)
{
#if defined(MKW_PSP_QA_PERF)
    if (unsigned(stage) < tevTraceStages.size()) {
        tevTraceStages[stage].coord = coord;
        tevTraceStages[stage].map = map;
    }
#endif
    if (stage != GX_TEVSTAGE0) return;
    tevTexture = coord == GX_TEXCOORD_NULL || static_cast<unsigned>(map) >= 8 ? GX_TEXMAP_NULL : map;
    PspGx::SelectTexture(tevTexture);
}

extern "C" void GXSetTexCoordBias(GXTexCoordID coord, GXBool s, GXBool t)
{
    if (coord != GX_TEXCOORD0) return;
    biasS = s != GX_FALSE;
    biasT = t != GX_FALSE;
}

extern "C" void GXSetZTexture(GXZTexOp operation, GXTexFmt format, u32 bias)
{
    zTextureOperation = operation;
    zTextureFormat = format;
    zTextureBias = bias & 0xffffff;
}

extern "C" void GXSetLineWidth(u8 width, GXTexOffset offset)
{
    lineWidth = width;
    lineOffset = offset;
}

extern "C" void GXSetPointSize(u8 size, GXTexOffset offset)
{
    pointSize = size;
    pointOffset = offset;
}

extern "C" void GXEnableTexOffsets(GXTexCoordID coord, GXBool line, GXBool point)
{
    if (coord != GX_TEXCOORD0) return;
    lineTextureOffset = line != GX_FALSE;
    pointTextureOffset = point != GX_FALSE;
}

extern "C" void GXClearBoundingBox()
{
    boundingBox = {1023, 0, 1023, 0};
    bp[0x55] = 1023;
    bp[0x56] = 1023;
}

extern "C" void GXReadBoundingBox(u16* left, u16* right, u16* top, u16* bottom)
{
    if (left) *left = boundingBox[0];
    if (right) *right = boundingBox[1];
    if (top) *top = boundingBox[2];
    if (bottom) *bottom = boundingBox[3];
}

extern "C" void GXApplyBPReg(u8 reg, u32 value)
{
    if (reg == 0xfe) {
        bpMask = value & 0xffffff;
        return;
    }
    value = bp[reg] = (bp[reg] & ~bpMask) | (value & bpMask);
    bpMask = 0xffffff;
    switch (reg) {
    case 0x00: {
        GXSetCoPlanar((value >> 19) & 1);
        GXSetNumTevStages(((value >> 10) & 15) + 1);
        const unsigned cull = (value >> 14) & 3;
        GXSetCullMode(static_cast<GXCullMode>(((cull & 1) << 1) | (cull >> 1)));
        break;
    }
    case 0x20: case 0x21: {
        const auto topLeft = bp[0x20], bottomRight = bp[0x21];
        const int left = int((topLeft >> 12) & 2047) - 342;
        const int top = int(topLeft & 2047) - 342;
        const int right = int((bottomRight >> 12) & 2047) - 342;
        const int bottom = int(bottomRight & 2047) - 342;
        scissor = {left, top, std::max(0, right - left + 1), std::max(0, bottom - top + 1)};
        break;
    }
    case 0x22:
        GXSetLineWidth(value & 255, static_cast<GXTexOffset>((value >> 16) & 7));
        GXSetPointSize((value >> 8) & 255, static_cast<GXTexOffset>((value >> 19) & 7));
        break;
    case 0x28:
        GXSetTevOrder(GX_TEVSTAGE0, static_cast<GXTexCoordID>((value >> 3) & 7),
                      (value & 64) ? static_cast<GXTexMapID>(value & 7) : GX_TEXMAP_NULL, GX_COLOR0A0);
        break;
    case 0x30:
        GXEnableTexOffsets(GX_TEXCOORD0, (value >> 18) & 1, (value >> 19) & 1);
        textureScaleS = (value & 0xffff) + 1;
        biasS = (value & 0x10000) != 0;
        break;
    case 0x31:
        textureScaleT = (value & 0xffff) + 1;
        biasT = (value & 0x10000) != 0;
        break;
    case 0x49:
        copySource.x = value & 1023;
        copySource.y = (value >> 10) & 1023;
        break;
    case 0x4a:
        copySource.width = (value & 1023) + 1;
        copySource.height = ((value >> 10) & 1023) + 1;
        break;
    case 0x4f:
        copyClearColor = (copyClearColor & 0x00ffff00) | (value & 255) | ((value & 0xff00) << 16);
        break;
    case 0x50:
        copyClearColor = (copyClearColor & 0xff0000ff) | ((value & 255) << 16) | (value & 0xff00);
        break;
    case 0x51:
        copyClearDepth = (value & 0xffffff) >> 8;
        break;
    case 0x52:
        if (value & (1u << 14)) {
            GXSetCopyClamp(static_cast<GXFBClamp>(value & 3));
            GXSetDispCopyFrame2Field((value >> 12) & 3);
            GXSetDispCopyGamma(static_cast<GXGamma>((value >> 7) & 3));
        }
        break;
    case 0x53:
    case 0x54: {
        for (unsigned i = 0; i < 4; ++i) copyFilter[i] = (bp[0x53] >> (6*i)) & 63;
        for (unsigned i = 0; i < 3; ++i) copyFilter[4 + i] = (bp[0x54] >> (6*i)) & 63;
        constexpr std::array<uint8_t, 7> defaultFilter{0, 0, 21, 22, 21, 0, 0};
        filterDisplay = copyFilter != defaultFilter;
        break;
    }
    case 0x55:
    case 0x56: {
        const unsigned axis = (reg - 0x55) * 2;
        boundingBox[axis] = value & 1023;
        boundingBox[axis + 1] = (value >> 10) & 1023;
        break;
    }
    case 0x59:
        GXSetScissorBoxOffset(int((value & 1023) * 2) - 342,
                              int(((value >> 10) & 1023) * 2) - 342);
        break;
    case 0x40:
        GXSetZMode(value & 1, static_cast<GXCompare>((value >> 1) & 7), (value >> 4) & 1);
        break;
    case 0x41: {
        const auto mode = value & 0x800 ? GX_BM_SUBTRACT :
                          value & 1 ? GX_BM_BLEND : value & 2 ? GX_BM_LOGIC : GX_BM_NONE;
        GXSetBlendMode(mode, static_cast<GXBlendFactor>((value >> 8) & 7),
                       static_cast<GXBlendFactor>((value >> 5) & 7),
                       static_cast<GXLogicOp>((value >> 12) & 15));
        GXSetDither((value >> 2) & 1);
        GXSetColorUpdate((value >> 3) & 1);
        GXSetAlphaUpdate((value >> 4) & 1);
        // A decoded mode can normalize the blend/logic bits. Preserve the
        // actual register word as the source for later masked commands.
        bp[0x41] = value;
        break;
    }
    case 0x42:
        GXSetDstAlpha((value >> 8) & 1, value & 255);
        break;
    case 0x43: {
        constexpr GXPixelFmt formats[] = {GX_PF_RGB8_Z24, GX_PF_RGBA6_Z24, GX_PF_RGB565_Z16,
                                          GX_PF_Z24, GX_PF_Y8, GX_PF_YUV420};
        GXSetZCompLoc((value >> 6) & 1);
        const unsigned format = value & 7;
        if (format < std::size(formats))
            GXSetPixelFmt(formats[format], static_cast<GXZFmt16>((value >> 3) & 7));
        break;
    }
    case 0xc0:
        // The material display list writes stage 0's combiner directly.
        // Use the same PSP mapping as the GX API call.
        GXSetTevColorIn(GX_TEVSTAGE0, static_cast<GXTevColorArg>((value >> 12) & 15),
                        static_cast<GXTevColorArg>((value >> 8) & 15),
                        static_cast<GXTevColorArg>((value >> 4) & 15),
                        static_cast<GXTevColorArg>(value & 15));
        GXSetTevColorOp(GX_TEVSTAGE0, static_cast<GXTevOp>((value >> 18) & 1),
                        static_cast<GXTevBias>((value >> 16) & 3),
                        static_cast<GXTevScale>((value >> 20) & 3),
                        static_cast<GXBool>((value >> 19) & 1),
                        static_cast<GXTevRegID>((value >> 22) & 3));
        break;
    case 0xc1:
        GXSetTevAlphaIn(GX_TEVSTAGE0, static_cast<GXTevAlphaArg>((value >> 13) & 7),
                        static_cast<GXTevAlphaArg>((value >> 10) & 7),
                        static_cast<GXTevAlphaArg>((value >> 7) & 7),
                        static_cast<GXTevAlphaArg>((value >> 4) & 7));
        GXSetTevAlphaOp(GX_TEVSTAGE0, static_cast<GXTevOp>((value >> 18) & 1),
                        static_cast<GXTevBias>((value >> 16) & 3),
                        static_cast<GXTevScale>((value >> 20) & 3),
                        static_cast<GXBool>((value >> 19) & 1),
                        static_cast<GXTevRegID>((value >> 22) & 3));
        break;
    case 0xe0: case 0xe1: case 0xe2: case 0xe3:
    case 0xe4: case 0xe5: case 0xe6: case 0xe7:
        if ((reg == 0xe2 || reg == 0xe3) && !(value & 0x800000u))
            tevRegisterCopy.InvalidateRegister();
        if (value & 0x800000u) tevKnownKonstColors &= ~(1u << ((reg - 0xe0) / 2));
        break;
    case 0xf6:
        tevKonstSelection = GX_TEV_KCSEL_1;
        break;
    case 0xf4:
        zTextureBias = value;
        break;
    case 0xf5: {
        constexpr GXTexFmt formats[] = {GX_TF_Z8, GX_TF_Z16, GX_TF_Z24X8, GX_TF_Z24X8};
        GXSetZTexture(static_cast<GXZTexOp>((value >> 2) & 3), formats[value & 3], zTextureBias);
        break;
    }
    case 0xf3:
        GXSetAlphaCompare(static_cast<GXCompare>((value >> 16) & 7), value & 255,
                          static_cast<GXAlphaOp>((value >> 22) & 3),
                          static_cast<GXCompare>((value >> 19) & 7), (value >> 8) & 255);
        break;
    }
}

namespace PspGx {
#if defined(MKW_PSP_QA_PERF)
bool ShouldTraceRaceFrame()
{
    // VI can present the XFB on the tick after the copy.
    return TraceRaceDraw() && (SampleRaceTarget() || SampleRaceTarget(g_gxFrameCount - 1));
}
#endif

static bool ClearRegion(ScreenRect region, uint32_t rgba, unsigned depth, int buffers)
{
    if (!buffers || region.left >= region.right || region.top >= region.bottom) return true;
    if (!Start()) return false;
#if defined(MKW_PSP_QA_PERF)
    const bool race = TraceRaceDraw();
    const bool sample = race && SampleRaceTarget();
    const uint32_t* color = nullptr;
    unsigned before = 0;
    if (race) ++raceDrawStats.clears;
    if (sample) {
        const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
        color = reinterpret_cast<const uint32_t*>(vram + kColor);
        before = CountColorSamples(color);
    }
#endif
    sceGuScissor(region.left, region.top, region.right, region.bottom);
    sceGuPixelMask(0);
    sceGuDepthMask(GU_FALSE);
    sceGuClearColor(rgba);
    sceGuClearStencil(rgba >> 24);
    sceGuClearDepth(depth);
    sceGuClear(buffers);
    const bool finished = Finish();
#if defined(MKW_PSP_QA_PERF)
    if (sample && finished) {
        char line[224];
        std::snprintf(line, sizeof(line),
                     "[psp race clear] frame=%d clear=%u after_copy=%u rect=%d,%d..%d,%d "
                     "rgba=%08x buffers=%x color_before=%u color_after=%u\n",
                     g_gxFrameCount, raceDrawStats.clears, raceDrawStats.textureCopies,
                     region.left, region.top, region.right, region.bottom, rgba,
                     static_cast<unsigned>(buffers), before, CountColorSamples(color));
        std::fputs(line, stderr);
    }
#endif
    return finished;
}

bool Clear(uint32_t rgba, unsigned depth)
{
    return ClearRegion({0, 0, kWidth, kHeight}, rgba, depth,
                       GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
}

static bool ClearAfterCopy(ScreenRect region)
{
    // GXCopyTex and GXCopyDisp force depth writes for the clear, while
    // preserving the pixel engine's color and alpha write enables.
    const int buffers = GU_DEPTH_BUFFER_BIT |
        (raster.colorWrite ? GU_COLOR_BUFFER_BIT : 0) |
        (raster.alphaWrite && raster.pixelFormat == GX_PF_RGBA6_Z24 ? GU_STENCIL_BUFFER_BIT : 0);
    return ClearRegion(region, copyClearColor, copyClearDepth, buffers);
}

bool ClearAfterDisplayCopy()
{
    return ClearAfterCopy(ToScreen(copySource));
}

bool ClearAfterTextureCopy(unsigned left, unsigned top, unsigned width, unsigned height)
{
    return ClearAfterCopy(ToScreen({left, top, width, height}));
}

void BindTexture(TextureView view)
{
    texture = view;
}

void FlushDrawBatch()
{
    if (!Finish()) throw std::runtime_error("PSP GX draw batch synchronization failed");
}

bool Draw(Primitive primitive, std::span<const Vertex> vertices, bool textured)
{
#if defined(MKW_PSP_QA_PERF)
    const bool suppliedTexCoords = textured;
#endif
    const bool points = primitive == Primitive::Points;
    const bool lines = primitive == Primitive::Lines;
    const bool expand = points || lines;
    if (vertices.empty() || (!expand && raster.cull == GX_CULL_ALL)) return true;
    if ((points && pointSize == 0) || (lines && lineWidth == 0)) return true;
    // Early depth can update depth even when alpha rejects every fragment.
    // This case can use one depth-only GU draw with the original comparison.
    const bool depthOnly = raster.alphaCompare == GX_NEVER;
    if (depthOnly && (!raster.earlyDepth || !raster.depthWrite)) return true;
    if (depthOnly || !tevStages || tevTexture == GX_TEXMAP_NULL || tevMode == GX_PASSCLR)
        textured = false;
    const auto clip = ToScreen({scissor.x - scissorOffsetX, scissor.y - scissorOffsetY,
                                scissor.width, scissor.height});
    if (scissor.width <= 0 || scissor.height <= 0 ||
        clip.left >= clip.right || clip.top >= clip.bottom) return true;
    constexpr size_t maxVertices = (sizeof(commands) - 4096) / sizeof(DrawVertex);
    const size_t step = lines ? 2 : 1;
    const size_t maxInput = expand ? (maxVertices / 6) * step : maxVertices;
    if (vertices.size() > maxInput) {
        if (!expand) return false;
        while (!vertices.empty()) {
            const size_t count = std::min(vertices.size(), maxInput);
            if (!Draw(primitive, vertices.first(count), textured)) return false;
            vertices = vertices.subspan(count);
        }
        return true;
    }
    PSP_FINE_TIME_SCOPE(nativeDraw);
    const size_t outputCount = expand ? vertices.size() / step * 6 : vertices.size();
    const bool haveKonst = tevStages == 1 &&
        tevKonstSelection >= GX_TEV_KCSEL_K0 && tevKonstSelection <= GX_TEV_KCSEL_K3 &&
        (tevKnownKonstColors & (1u << (tevKonstSelection - GX_TEV_KCSEL_K0)));
    uint32_t konstRgb = 0;
    if (haveKonst) {
        const auto color = tevKonstColors[tevKonstSelection - GX_TEV_KCSEL_K0];
        konstRgb = uint32_t(color.r) | (uint32_t(color.g) << 8) | (uint32_t(color.b) << 16);
    }
    const bool threshold = haveKonst && tevKonstSubtract && tevColorSubtractDouble;
    if (textured) RefreshTexture(threshold ? konstRgb : kNoTextureThreshold);
    const bool batch = UseDrawBatch();
    if (!Start(batch ? outputCount * sizeof(DrawVertex) : 0)) return false;
    const int modes[] = {GU_POINTS, GU_LINES, GU_LINE_STRIP, GU_TRIANGLES,
                         GU_TRIANGLE_STRIP, GU_TRIANGLE_FAN};
    auto* target = static_cast<DrawVertex*>(sceGuGetMemory(outputCount * sizeof(DrawVertex)));
    const float scaleS = textureScaleS ? float(textureScaleS) / texture.sampleStep : texture.width;
    const float scaleT = textureScaleT ? float(textureScaleT) / texture.sampleStep : texture.height;
    const bool sampleDepth = !raster.earlyDepth &&
        (zTextureOperation == GX_ZT_REPLACE || zTextureOperation == GX_ZT_ADD);
    const bool useKonst = textured && texture.pixels && haveKonst && tevKonstModulate &&
        tevColorPassThrough;
    const bool useThreshold = textured && texture.pixels && threshold;
#if defined(MKW_PSP_QA_PERF)
    const bool probeVertexRgb = textured && texture.pixels && tevMode == GX_MODULATE &&
        raster.colorWrite && raster.depthTest && ProbeRaceVertexRgb();
#endif
    // A Z texture may still supply depth while TEV takes colour from a register.
    const auto registerColor = tevRegisterCopy.Resolve(tevStages);
    const auto convert = [&](const Vertex& v) {
        const float s = v.s * scaleS + (manualTextureScale && biasS ? 0.5f : 0);
        const float t = v.t * scaleT + (manualTextureScale && biasT ? 0.5f : 0);
        float depth = std::clamp(v.z, 0.0f, 1.0f);
        if (sampleDepth) {
            uint32_t pixel = 0;
            if (textured && texture.pixels && std::isfinite(s) && std::isfinite(t)) {
                const auto texel = [](float coord, unsigned extent, bool clamp) {
                    if (clamp) return unsigned(std::clamp(coord, 0.0f, float(extent - 1)));
                    const float wrapped = std::fmod(std::floor(coord), float(extent));
                    return unsigned(wrapped < 0 ? wrapped + extent : wrapped);
                };
                const unsigned x = texel(s, texture.width, texture.clampS);
                const unsigned y = texel(t, texture.height, texture.clampT);
                pixel = texture.pixels[y * texture.stride + x];
            }
            uint32_t sample = Channel(pixel, 24);
            if (zTextureFormat == GX_TF_Z16)
                sample = (sample << 8) | Channel(pixel, 0);
            else if (zTextureFormat != GX_TF_Z8)
                sample = (Channel(pixel, 0) << 16) | (Channel(pixel, 8) << 8) | Channel(pixel, 16);
            const uint32_t previous = zTextureOperation == GX_ZT_ADD ?
                uint32_t(depth * 16777216.0f + 0.5f) : 0;
            depth = ((previous + sample + zTextureBias) & 0xffffff) / 16777216.0f;
        }
        uint32_t rgba = registerColor.value_or(v.rgba);
        if (useKonst) rgba = (rgba & 0xff000000u) | konstRgb;
        if (useThreshold) rgba |= 0x00ffffffu;
#if defined(MKW_PSP_QA_PERF)
        // Isolate vertex RGB from texture RGB while preserving source alpha,
        // depth, coverage, and the same texture combine mode.
        if (probeVertexRgb) rgba |= 0x00ffffffu;
#endif
        return DrawVertex{s, t, rgba, (v.x + 1.0f) * kWidth / 2,
                          (1.0f - v.y) * kHeight / 2, depth * 65535};
    };
    if (expand) {
        const float radius = (points ? pointSize : lineWidth) / 12.0f;
        const float offset = points ? (pointTextureOffset ? primitiveOffsets[pointOffset & 7] : 0) :
                                      (lineTextureOffset ? primitiveOffsets[lineOffset & 7] : 0);
        for (size_t i = 0; i + step <= vertices.size(); i += step) {
            const auto a = convert(vertices[i]);
            const auto b = convert(vertices[i + step - 1]);
            DrawVertex corners[]{a, b, b, a};
            if (points) {
                corners[0].x -= radius * kWidth / 640;
                corners[1].x += radius * kWidth / 640;
                corners[2].x += radius * kWidth / 640;
                corners[3].x -= radius * kWidth / 640;
                corners[0].y -= radius * kHeight / 480;
                corners[1].y -= radius * kHeight / 480;
                corners[2].y += radius * kHeight / 480;
                corners[3].y += radius * kHeight / 480;
                corners[1].s += offset * scaleS;
                corners[2].s += offset * scaleS;
                corners[2].t += offset * scaleT;
                corners[3].t += offset * scaleT;
            } else {
                const bool horizontal = std::abs(b.x - a.x) * 640 / kWidth >
                                        std::abs(b.y - a.y) * 480 / kHeight;
                const float dx = horizontal ? 0 : radius * kWidth / 640;
                const float dy = horizontal ? radius * kHeight / 480 : 0;
                corners[0].x -= dx;
                corners[1].x -= dx;
                corners[2].x += dx;
                corners[3].x += dx;
                corners[0].y -= dy;
                corners[1].y -= dy;
                corners[2].y += dy;
                corners[3].y += dy;
                corners[2].s += offset * scaleS;
                corners[3].s += offset * scaleS;
            }
            const unsigned indices[] = {0, 1, 2, 0, 2, 3};
            for (unsigned index : indices) *target++ = corners[index];
        }
        target -= outputCount;
    } else {
        for (size_t i = 0; i < vertices.size(); ++i) target[i] = convert(vertices[i]);
    }
    if (textured && texture.pixels && !registerColor) {
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexImage(0, texture.stride, texture.rows, texture.stride, texture.pixels);
        sceGuTexWrap(texture.clampS ? GU_CLAMP : GU_REPEAT, texture.clampT ? GU_CLAMP : GU_REPEAT);
        const int filter = texture.linear ? GU_LINEAR : GU_NEAREST;
        sceGuTexFilter(filter, filter);
        int function = GU_TFX_MODULATE;
        if (tevMode == GX_DECAL) function = GU_TFX_DECAL;
        else if (tevMode == GX_REPLACE) function = GU_TFX_REPLACE;
        else if (tevMode == GX_BLEND) {
            function = GU_TFX_BLEND;
            sceGuTexEnvColor(0xffffffffu);
        }
        // A single TEV stage may combine texture RGB with the raster alpha.
        // GU_TCC_RGB keeps that alpha for MODULATE and REPLACE.
        const bool rasterAlpha = tevStages == 1 && tevRasterAlpha && tevAlphaPassThrough &&
            (function == GU_TFX_MODULATE || function == GU_TFX_REPLACE);
        sceGuTexFunc(function, rasterAlpha ? GU_TCC_RGB : GU_TCC_RGBA);
    } else {
        sceGuDisable(GU_TEXTURE_2D);
    }
    // GU does not expose the Wii's post-depth coverage. Track a conservative
    // draw extent in guest coordinates, restricted to the active scissor.
    float left = clip.right, right = clip.left, top = clip.bottom, bottom = clip.top;
    for (size_t i = 0; i < outputCount; ++i) {
        left = std::min(left, target[i].x);
        right = std::max(right, target[i].x);
        top = std::min(top, target[i].y);
        bottom = std::max(bottom, target[i].y);
    }
    left = std::max(left, float(clip.left));
    right = std::min(right, float(clip.right));
    top = std::max(top, float(clip.top));
    bottom = std::min(bottom, float(clip.bottom));
    if (left < right && top < bottom && raster.alphaCompare != GX_NEVER) {
        boundingBox[0] = std::min(boundingBox[0], u16(left * 640 / kWidth));
        boundingBox[1] = std::max(boundingBox[1], u16(std::ceil(right * 640 / kWidth) - 1));
        boundingBox[2] = std::min(boundingBox[2], u16(top * 480 / kHeight));
        boundingBox[3] = std::max(boundingBox[3], u16(std::ceil(bottom * 480 / kHeight) - 1));
        for (unsigned axis = 0; axis < 2; ++axis) {
            bp[0x55 + axis] = boundingBox[2*axis] | (uint32_t(boundingBox[2*axis + 1]) << 10);
        }
    }
#if defined(MKW_PSP_QA_PERF)
    static const bool reuseRaster = [] {
        auto* marker = std::fopen("qa-cache-menu-raster", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    static RasterState appliedRaster;
    static ScreenRect appliedClip{};
    static bool appliedDepthOnly, appliedExpand;
    const bool useRasterCache = reuseRaster && batch;
    if (useRasterCache && rasterStateApplied && appliedRaster == raster &&
        appliedDepthOnly == depthOnly && appliedExpand == expand &&
        appliedClip.left == clip.left && appliedClip.top == clip.top &&
        appliedClip.right == clip.right && appliedClip.bottom == clip.bottom) {
        ++PspMenuTiming::rasterReuses;
    } else {
#endif
        sceGuScissor(clip.left, clip.top, clip.right, clip.bottom);
        ApplyRasterState(depthOnly);
        if (expand) sceGuDisable(GU_CULL_FACE);
#if defined(MKW_PSP_QA_PERF)
        if (useRasterCache) {
            appliedRaster = raster;
            appliedClip = clip;
            appliedDepthOnly = depthOnly;
            appliedExpand = expand;
            rasterStateApplied = true;
        }
    }
#endif
#if defined(MKW_PSP_QA_PERF)
    const bool probeDepth = raster.depthTest && !depthOnly && raster.colorWrite &&
        raster.pixelFormat != GX_PF_Z24 && ProbeRaceDepthCompare();
    const uint32_t* compositeColor = nullptr;
    unsigned brightBefore = 0;
    if (probeDepth) {
        rasterStateApplied = false;
        // Let color through without altering depth for the subsequent draws.
        sceGuDepthFunc(GU_ALWAYS);
        sceGuDepthMask(GU_TRUE);
    }
    if (TraceRaceDraw()) {
        ++raceDrawStats.draws;
        if (g_gxFrameCount == 590 && raceDrawStats.textureCopies >= 4 &&
            raceDrawStats.textureCopies <= 10 && raceDrawStats.draws <= 16) {
            char line[224];
            std::snprintf(line, sizeof(line),
                          "[psp race postfx] draw=%u after_copy=%u texture=%ux%u stages=%u "
                          "blend=%u:%u:%u vertex=%08x coords=%u map=%x threshold=%u\n",
                          raceDrawStats.draws, raceDrawStats.textureCopies,
                          textured && texture.pixels ? texture.width : 0,
                          textured && texture.pixels ? texture.height : 0, tevStages,
                          unsigned(raster.blend), unsigned(raster.source),
                          unsigned(raster.destination), target[0].rgba,
                          unsigned(suppliedTexCoords), tevTexture, unsigned(useThreshold));
            std::fputs(line, stderr);
            for (unsigned i = 0; i < std::min<size_t>(tevStages, tevTraceStages.size()); ++i) {
                const auto& stage = tevTraceStages[i];
                const auto color = tevTraceConstants[i];
                std::snprintf(line, sizeof(line),
                              "[psp race postfx tev] stage=%u inputs=%04x op_bias_scale_out=%02x "
                              "preset=%02x konst=%02x konst_reg=%02x%02x%02x%02x coord=%x map=%x\n",
                              i, stage.inputs, stage.operation, stage.preset, stage.constant,
                              color.r, color.g, color.b, color.a, stage.coord, stage.map);
                std::fputs(line, stderr);
            }
        }
        raceDrawStats.colorMasked += !raster.colorWrite;
        raceDrawStats.depthFormat += raster.pixelFormat == GX_PF_Z24;
        raceDrawStats.alphaRejected += depthOnly;
        if (!depthOnly && raster.colorWrite && raster.pixelFormat != GX_PF_Z24) {
            ++raceDrawStats.colorDraws;
            raceDrawStats.texturedColorDraws += textured && texture.pixels;
            raceDrawStats.visibleColorBounds += left < right && top < bottom;
        }
        raceDrawStats.depthProbeDraws += probeDepth;
        raceDrawStats.neutralRgbDraws += probeVertexRgb;
        raceDrawStats.depthColors += raster.colorWrite && raster.depthWrite && !depthOnly;
        if (!batch && raceDrawStats.textureCopies >= 3 && SampleRaceTarget() &&
            !depthOnly && raster.colorWrite && right - left >= kWidth * 0.85f &&
            bottom - top >= kHeight * 0.85f) {
            const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
            compositeColor = reinterpret_cast<const uint32_t*>(vram + kColor);
            brightBefore = CountBrightSamples(compositeColor, kWidth, kHeight, kStride);
        }
        const bool blackQuad = !textured && !depthOnly && raster.colorWrite &&
            (target[0].rgba & 0xffffffu) == 0 && left <= 1 && top <= 1 &&
            right >= kWidth - 1 && bottom >= kHeight - 1;
        if (blackQuad) {
            ++raceDrawStats.fullBlack;
            if (!batch && SampleRaceTarget()) {
                const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
                raceDrawStats.beforeBlack = CountColorSamples(reinterpret_cast<const uint32_t*>(vram + kColor));
                raceDrawStats.blackAlpha = Channel(target[0].rgba, 24);
                raceDrawStats.blackBlend = raster.blend;
            }
        }
    }
#endif
    sceGuDrawArray(expand ? GU_TRIANGLES : modes[static_cast<unsigned>(primitive)],
                   GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   outputCount, nullptr, target);
#if defined(MKW_PSP_BOOT_TRACE)
    ++displayDraws;
    if (!textured && !depthOnly && raster.colorWrite && left <= 1 && top <= 1 &&
        right >= kWidth - 1 && bottom >= kHeight - 1) {
        fullScreenDraw = displayDraws;
        fullScreenColor = target[0].rgba;
    }
    static unsigned tracedDraws = 0;
    if (tracedDraws < 8) {
        ++tracedDraws;
        std::fprintf(stderr,
                     "[psp gx draw] primitive=%u vertices=%zu xy=(%.1f,%.1f) rgba=%08x "
                     "texture=%u color_write=%u depth_only=%u\n",
                     static_cast<unsigned>(primitive), outputCount,
                     double(target[0].x), double(target[0].y), target[0].rgba,
                     unsigned(textured && texture.pixels), unsigned(raster.colorWrite), unsigned(depthOnly));
    }
#endif
    if (!batch && !Finish()) return false;
#if defined(MKW_PSP_QA_PERF)
    if (compositeColor) {
        char line[256];
        std::snprintf(line, sizeof(line),
                      "[psp race composite] frame=%d draw=%u after_copy=%u bright=%u->%u "
                      "texture=%ux%u bright_texels=%u rgba=%08x blend=%u:%u:%u tev=%u stages=%u\n",
                      g_gxFrameCount, raceDrawStats.draws, raceDrawStats.textureCopies,
                      brightBefore, CountBrightSamples(compositeColor, kWidth, kHeight, kStride),
                      textured && texture.pixels ? texture.width : 0,
                      textured && texture.pixels ? texture.height : 0,
                      textured && texture.pixels ? CountBrightSamples(texture.pixels, texture.width,
                                                                     texture.height, texture.stride) : 0,
                      target[0].rgba,
                      unsigned(raster.blend), unsigned(raster.source), unsigned(raster.destination),
                      unsigned(tevMode), tevStages);
        std::fputs(line, stderr);
    }
#endif
#if defined(MKW_PSP_BOOT_TRACE)
    if (displayCopies == 119 && (displayDraws <= 4 || displayDraws % 20 == 0 || fullScreenDraw == displayDraws)) {
        const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
        const auto* color = reinterpret_cast<const uint32_t*>(vram + kColor);
        uint32_t sampled = 0;
        for (unsigned y = 0; y < kHeight; y += 16)
            for (unsigned x = 0; x < kWidth; x += 16)
                sampled |= color[y * kStride + x] & 0xffffffu;
        uint32_t texels = 0;
        if (textured && texture.pixels) {
            for (unsigned y = 0; y < texture.height; y += 4)
                for (unsigned x = 0; x < texture.width; x += 4)
                    texels |= texture.pixels[y * texture.stride + x];
        }
        std::fprintf(stderr, "[psp gx sample] draw=%u rgb=%06x vertex=%08x texture=%ux%u rgba=%08x "
                     "area=%.0f,%.0f,%.0f,%.0f depth=%u:%u cull=%u alpha=%u:%u blend=%u color=%u:%u\n",
                     displayDraws, sampled, target[0].rgba, texture.width, texture.height, texels,
                     double(left), double(top), double(right), double(bottom), raster.depthTest,
                     raster.depthCompare, raster.cull, raster.alphaCompare, raster.alphaReference,
                     raster.blend, raster.colorWrite, raster.pixelFormat);
    }
#endif
    return true;
}

bool CopyTexture(uint32_t guestAddress, unsigned left, unsigned top,
                 unsigned sourceWidth, unsigned sourceHeight,
                 unsigned width, unsigned height, unsigned format)
{
    namespace Encoder = aurora::gfx::efb_ram;
    if (!guestAddress || !width || !height || width > 1024 || height > 1024)
        return false;
    const auto kind = static_cast<GXTexFmt>(format);
    const auto bytes = Encoder::encoded_size(kind, width, height);
    const auto source = ToScreen({left, top, sourceWidth, sourceHeight});
    if (!bytes || source.left >= source.right || source.top >= source.bottom ||
        !Memory::Contains(guestAddress, bytes))
        return false;
    if (!ready && !Clear(0xff000000u)) return false;
    GXDrawDone();
#if defined(MKW_PSP_QA_PERF)
    if (TraceRaceDraw()) {
        ++raceDrawStats.textureCopies;
        if (SampleRaceTarget()) {
            const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
            char line[384];
            std::snprintf(line, sizeof(line),
                          "[psp race tex copy] frame=%d copy=%u color_samples=%u bright=%u source=%u,%u %ux%u "
                          "format=%x dst=%08x draws=%u color_draws=%u textured_color=%u visible_color_bounds=%u "
                          "color_masked=%u depth_format=%u alpha_rejected=%u bp41=%06x bp43=%06x\n",
                          g_gxFrameCount, raceDrawStats.textureCopies,
                          CountColorSamples(reinterpret_cast<const uint32_t*>(vram + kColor), source),
                          CountBrightSamples(reinterpret_cast<const uint32_t*>(vram + kColor) +
                                                 source.top * kStride + source.left,
                                             source.right - source.left, source.bottom - source.top, kStride),
                          left, top, sourceWidth, sourceHeight, format, guestAddress,
                          raceDrawStats.draws, raceDrawStats.colorDraws,
                          raceDrawStats.texturedColorDraws, raceDrawStats.visibleColorBounds,
                          raceDrawStats.colorMasked, raceDrawStats.depthFormat,
                          raceDrawStats.alphaRejected, bp[0x41], bp[0x43]);
            std::fputs(line, stderr);
        }
    }
#endif
    RecompMod::CheckExecutableWrite(guestAddress, bytes, 0);
    auto* output = Memory::GetPointer(guestAddress, bytes);
    const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
    const unsigned sw = source.right - source.left;
    const unsigned sh = source.bottom - source.top;
    if (kind == GX_TF_Z16) {
        const auto* depth = reinterpret_cast<const uint16_t*>(vram + kDepth);
        // The Wii Z16 RA8 copy stores the high depth byte as intensity.
        for (unsigned y = 0; y < (height + 3u) / 4u * 4u; y += 4) {
            for (unsigned x = 0; x < (width + 3u) / 4u * 4u; x += 4) {
                for (unsigned dy = 0; dy < 4; ++dy) {
                    const unsigned iy = source.top + std::min(y + dy, height - 1) * sh / height;
                    for (unsigned dx = 0; dx < 4; ++dx) {
                        const unsigned ix = source.left + std::min(x + dx, width - 1) * sw / width;
                        *output++ = 255;
                        *output++ = static_cast<uint8_t>(depth[iy * kStride + ix] >> 8);
                    }
                }
            }
        }
        return true;
    }
    const auto* input = reinterpret_cast<const uint8_t*>(
        vram + kColor + (source.top * kStride + source.left) * sizeof(uint32_t));
    return Encoder::encode(output, bytes, kind, width, height, input, sw, sh,
                           kStride * sizeof(uint32_t), Encoder::HostPixelOrder::RGBA);
}

bool CopyDisplay(uint32_t guestAddress, unsigned width, unsigned height)
{
    PSP_TIME_SCOPE(copy);
    if (!width || !height || width > 720 || height > 576) return false;
    if (!ready && !Clear(0xff000000u)) return false;
    if (!Finish()) return false;
    const auto source = ToScreen(copySource);
    if (source.left >= source.right || source.top >= source.bottom) return false;
    const unsigned sourceWidth = source.right - source.left;
    const unsigned sourceHeight = source.bottom - source.top;
    const unsigned stride = (width + 15) & ~15u;
    const unsigned bytes = stride * height * 2;
    if (!Memory::Contains(guestAddress, bytes)) return false;
    RecompMod::CheckExecutableWrite(guestAddress, bytes, 0);
    auto* output = Memory::GetPointer(guestAddress, bytes);
    const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
    const auto* input = reinterpret_cast<const uint32_t*>(vram + kColor);
#if defined(MKW_PSP_QA_PERF)
    if (TraceRaceDraw()) {
        if (SampleRaceTarget())
            ReportRaceDraw(input, reinterpret_cast<const uint16_t*>(vram + kDepth),
                           guestAddress, width, height, displayField);
        raceDrawStats = {};
    }
#endif
#if defined(MKW_PSP_BOOT_TRACE)
    if (++displayCopies <= 3 || displayCopies % 30 == 0) {
        uint32_t sampledColor = 0;
        for (unsigned y = source.top; y < source.bottom; y += 8)
            for (unsigned x = source.left; x < source.right; x += 8)
                sampledColor |= input[y * kStride + x] & 0xffffffu;
        std::fprintf(stderr, "[psp gx] copy=%u draws=%u efb_rgb=%06x xfb=%08x size=%ux%u\n",
                     displayCopies, displayDraws, sampledColor, guestAddress, width, height);
        if (fullScreenDraw) {
            std::fprintf(stderr, "[psp gx] last fullscreen solid draw=%u rgba=%08x\n",
                         fullScreenDraw, fullScreenColor);
        }
        const auto heap = mallinfo();
        std::fprintf(stderr, "[psp heap] used=%zu free=%zu top_chunk=%zu\n",
                     heap.uordblks, heap.fordblks, heap.keepcost);
    }
    displayDraws = 0;
    fullScreenDraw = 0;
#endif
    // Menu scanout consumes this image before GX clears or draws again.
    // Keep Wii-format copies for other scenes, field copies and copy effects.
    static const bool disableFilter = RuntimeConfigFile::DisableCopyFilter();
    const bool applyFilter = filterDisplay && !disableFilter;
    bool nativeLicence = false;
#if defined(MKW_PSP_QA_PERF)
    static const bool enableNativeLicence = [] {
        auto* marker = std::fopen("qa-native-licence-scanout", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    nativeLicence = enableNativeLicence;
#endif
    if (!applyFilter && displayField < 2 && displayGamma == GX_GM_1_0 &&
        PspCanPresentMenuFrame(width, height)) {
        uint32_t manager, section, id;
        if (Memory::TryRead32(0x809c1e38u, manager) && manager &&
            Memory::TryRead32(manager, section) && section && Memory::TryRead32(section, id) &&
            (id == 0x3f || id == 0x48 || (nativeLicence && id == 0x41))) {
            PspStageMenuFrame(guestAddress, input + source.top * kStride + source.left,
                              sourceWidth, sourceHeight);
            return true;
        }
    }
    const unsigned rowStep = displayField >= 2 ? 2 : 1;
    const unsigned firstRow = displayField == 3 ? 1 : 0;
    std::array<unsigned, 720> sourceColumns;
    for (unsigned x = 0; x < stride; ++x)
        sourceColumns[x] = std::min(x, width - 1) * sourceWidth / width;
    // Black backgrounds and flat menu panels have long runs of identical
    // scanlines. Identify them once, including rows outside a cropped source
    // that the vertical copy filter can sample.
    std::array<unsigned short, kHeight> rowId;
    const int first = applyFilter ? std::max(0, source.top - 3) : source.top;
    const int last = applyFilter ? std::min(int(kHeight), source.bottom + 3) : source.bottom;
    rowId[first] = first;
    const uint32_t* line = input + first * kStride + source.left;
    for (int y = first + 1; y < last; ++y) {
        line += kStride;
        rowId[y] = std::memcmp(line, line - kStride, sourceWidth * sizeof(*line)) == 0
            ? rowId[y - 1] : y;
    }
    const int clampTop = displayClamp & GX_CLAMP_TOP ? source.top : 0;
    const int clampBottom = displayClamp & GX_CLAMP_BOTTOM ? source.bottom - 1 : int(kHeight) - 1;
    const auto sameRow = [&](int y, int previous) {
        if (previous < 0) return false;
        if (y == previous) return true;
        if (!applyFilter) return rowId[y] == rowId[previous];
        for (int i = 0; i < 7; ++i) {
            if (copyFilter[i] &&
                rowId[std::clamp(y + i - 3, clampTop, clampBottom)] !=
                rowId[std::clamp(previous + i - 3, clampTop, clampBottom)])
                return false;
        }
        return true;
    };
    int previousCenter = -1;
    const uint8_t* previousRow = nullptr;
    for (unsigned y = firstRow; y < height; y += rowStep) {
        auto* outRow = output + y * stride * 2;
        const int center = source.top + y * sourceHeight / height;
        // Scaling up the PSP render target often maps adjacent XFB rows to
        // the same source row and filter taps.
        if (sameRow(center, previousCenter)) {
            std::memcpy(outRow, previousRow, stride * 2);
            continue;
        }
        previousCenter = center;
        previousRow = outRow;
        const auto* row = input + center * kStride + source.left;
        std::array<uint32_t, kWidth> filtered;
        if (applyFilter) {
            const int top = displayClamp & GX_CLAMP_TOP ? source.top : 0;
            const int bottom = displayClamp & GX_CLAMP_BOTTOM ? source.bottom - 1 : kHeight - 1;
            std::array<const uint32_t*, 7> taps{};
            for (unsigned i = 0; i < taps.size(); ++i) {
                const int sample = std::clamp(center + int(i) - 3, top, bottom);
                taps[i] = input + sample * kStride + source.left;
            }
            for (unsigned x = 0; x < sourceWidth; ++x) {
                std::array<unsigned, 3> rgb{};
                for (unsigned i = 0; i < taps.size(); ++i) {
                    if (!copyFilter[i]) continue;
                    const auto pixel = taps[i][x];
                    for (unsigned c = 0; c < rgb.size(); ++c)
                        rgb[c] += copyFilter[i] * Channel(pixel, 8*c);
                }
                filtered[x] = std::min(255u, rgb[0] >> 6) |
                              (std::min(255u, rgb[1] >> 6) << 8) |
                              (std::min(255u, rgb[2] >> 6) << 16);
            }
            row = filtered.data();
        }
        for (unsigned x = 0; x < stride; x += 2) {
            const unsigned left = sourceColumns[x];
            const unsigned right = sourceColumns[x + 1];
            if (displayGamma == GX_GM_1_0)
                WritePair(outRow, row[left], row[right]);
            else
                WritePair(outRow, ApplyDisplayGamma(row[left]), ApplyDisplayGamma(row[right]));
            outRow += 4;
        }
    }
    return true;
}
}
