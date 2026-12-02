// gx_copy.cpp - Framebuffer Copy Operations
#include "gx_internal.h"

#include "psp_gx_target.h"
extern "C" void GxNotifyDisplayListMemoryWrite(uint32_t address, uint32_t size);

#include <dolphin/gx/GXAurora.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <vector>

namespace {
// Copy destinations stay GPU-only until an explicit/lazy readback. Track the
// guest ranges that own those results so a later data-cache flush over a reused
// allocation can retire the stale GPU texture before it is considered by a
// subsequent GXLoadTexObj. There is at most one live range per destination;
// rewriting the destination replaces its previous extent.
std::mutex g_efbCopyDestinationsMutex;
std::map<uint32_t, uint32_t> g_efbCopyDestinations;
uint32_t g_largestEfbCopyDestination = 0;

void RememberEfbCopyDestination(uint32_t addr, uint32_t size) {
    if (size == 0) {
        return;
    }
    std::lock_guard<std::mutex> guard(g_efbCopyDestinationsMutex);
    g_efbCopyDestinations[CanonicalizeGxMainRamAddress(addr)] = size;
    // A conservative monotonic maximum lets invalidation jump directly to
    // the only map interval that could overlap instead of walking every copy
    // destination on every DCStoreRange.
    g_largestEfbCopyDestination = std::max(g_largestEfbCopyDestination, size);
}

} // namespace

void InvalidateEfbCopyDestinationsForRange(uint32_t addr, uint32_t size) {
    // The PSP writes texture copies straight to guest RAM, so there is no
    // separate GPU copy object to retire.
    if (!size) return;
    if (Memory::Contains(addr, size))
        PspGx::InvalidateTextureRange(Memory::GetPointer(addr, size), size);
    else
        GXInvalidateTexAll();
}

// ============================================================================
// Display Copy Source/Destination
// ============================================================================

extern "C" void GX__SetDispCopySrc_8016f438(uint32_t l, uint32_t t, uint32_t w, uint32_t h) {
    GXSetDispCopySrc((u16)l, (u16)t, (u16)w, (u16)h);
}
PPC_NATIVE_OVERRIDE_VOID(8016f438, GX__SetDispCopySrc_8016f438, (uint32_t l, uint32_t t, uint32_t w, uint32_t h), (l, t, w, h));

static uint16_t pspCopyWidth = 640;
static uint16_t pspCopyHeight = 480;

extern "C" void GX__SetDispCopyDst_8016f4b8(uint32_t w, uint32_t h) {
    pspCopyWidth = static_cast<uint16_t>(w);
    pspCopyHeight = static_cast<uint16_t>(h);
}
PPC_NATIVE_OVERRIDE_VOID(8016f4b8, GX__SetDispCopyDst_8016f4b8, (uint32_t w, uint32_t h), (w, h));

// ============================================================================
// Texture Copy Source/Destination
// ============================================================================

extern "C" void GX__SetTexCopySrc_8016f478(uint32_t l, uint32_t t, uint32_t w, uint32_t h) {
    g_texCopyState.srcLeft=(u16)l; g_texCopyState.srcTop=(u16)t;
    g_texCopyState.srcWidth=(u16)w; g_texCopyState.srcHeight=(u16)h;
}
PPC_NATIVE_OVERRIDE_VOID(8016f478, GX__SetTexCopySrc_8016f478, (uint32_t l, uint32_t t, uint32_t w, uint32_t h), (l, t, w, h));

extern "C" void GX__SetTexCopyDst_8016f4dc(uint32_t w, uint32_t h, uint32_t f, uint32_t m) {
    g_texCopyState.dstWidth=(u16)w; g_texCopyState.dstHeight=(u16)h;
    g_texCopyState.dstFormat=f; g_texCopyState.dstMipmap=m;
}
PPC_NATIVE_OVERRIDE_VOID(8016f4dc, GX__SetTexCopyDst_8016f4dc, (uint32_t w, uint32_t h, uint32_t f, uint32_t m), (w, h, f, m));

extern "C" void GX__SetCopyFilter_8016fa40(uint32_t aa, uint32_t spa, uint32_t vf, uint32_t vfa) {
    uint8_t sp[12][2]={}, vfb[7]={};
    if(spa) std::memcpy(sp, GuestToHostPtr(spa, 24), 24);
    if(vfa) std::memcpy(vfb, GuestToHostPtr(vfa, 7), 7);
    GXSetCopyFilter((GXBool)aa, sp, (GXBool)vf, vfb);
}
PPC_NATIVE_OVERRIDE_VOID(8016fa40, GX__SetCopyFilter_8016fa40, (uint32_t aa, uint32_t spa, uint32_t vf, uint32_t vfa), (aa, spa, vf, vfa));

extern "C" void GX__SetDispCopyGamma_8016fc24(uint32_t g) { GXSetDispCopyGamma((GXGamma)g); }
PPC_NATIVE_OVERRIDE_VOID(8016fc24, GX__SetDispCopyGamma_8016fc24, (uint32_t g), (g));

// ============================================================================
// Copy Execution
// ============================================================================

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
void PspQaAdvanceRetrace();

bool PspGx::SkipQaMenuFrame()
{
    static const bool enabled = [] {
        if (auto* marker = std::fopen("qa-fast-menu", "rb")) {
            std::fclose(marker);
            std::fputs("[psp qa] rendering one in twelve menu frames\n", stderr);
            return true;
        }
        return false;
    }();
    if (!enabled || g_gxFrameCount % 12 == 0) return false;
    uint32_t manager, section, id;
    return Memory::TryRead32(0x809c1e38u, manager) && manager &&
           Memory::TryRead32(manager, section) && section &&
           Memory::TryRead32(section, id) && id >= 0x3f && id <= 0x48;
}
#endif

extern "C" void GX__CopyDisp_8016fc38(uint32_t da, uint32_t c) {
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    if (PspGx::SkipQaMenuFrame()) {
        ++g_gxFrameCount;
        PspQaAdvanceRetrace();
        return;
    }
#endif
#if defined(MKW_PSP_BOOT_SAMPLER)
    const auto checkpoint = [da](const char* phase) {
        if (g_gxFrameCount > 3) return;
        if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
            std::fprintf(log, "GX frame %s count=%d xfb=%08x size=%ux%u\n",
                         phase, g_gxFrameCount, da, pspCopyWidth, pspCopyHeight);
            std::fclose(log);
        }
    };
    checkpoint("copy starting");
#endif
    if (!PspGx::CopyDisplay(da, pspCopyWidth, pspCopyHeight))
        throw std::runtime_error("PSP GX display copy has no valid render target or XFB");
    ++g_gxFrameCount;
#if defined(MKW_PSP_BOOT_SAMPLER)
    checkpoint("copy finished");
#endif
    VI_HLE_SetXfbReady(da);
    VI_HLE_PresentFrame(true, true);
#if defined(MKW_PSP_BOOT_SAMPLER)
    checkpoint("present returned");
#endif
    if (c && !PspGx::ClearAfterDisplayCopy())
        throw std::runtime_error("PSP GX render target could not be cleared");
}

PPC_NATIVE_OVERRIDE_VOID(8016fc38, GX__CopyDisp_8016fc38, (uint32_t da, uint32_t c), (da, c));


extern "C" void GX__CopyTex_8016fd74(uint32_t da, uint32_t c) {
    const auto& copy = g_texCopyState;
#if defined(MKW_PSP_BOOT_TRACE)
    static unsigned badDestinationLogs = 0;
    if (da < 0x80000000u || !Memory::Contains(da, 0x4800)) {
        if (badDestinationLogs++ < 8) {
            const auto* ctx = TryGetCpuContext();
            std::fprintf(stderr, "[psp gx copy] dst=%08x c=%u src=%u,%u %ux%u out=%ux%u fmt=%u lr=%08x\n",
                         da, c, copy.srcLeft, copy.srcTop, copy.srcWidth, copy.srcHeight,
                         copy.dstWidth, copy.dstHeight, copy.dstFormat, ctx ? ctx->lr : 0);
            std::fflush(stderr);
        }
    }
#endif
    if (!PspGx::CopyTexture(da, copy.srcLeft, copy.srcTop, copy.srcWidth, copy.srcHeight,
                           copy.dstWidth, copy.dstHeight, copy.dstFormat)) {
#if defined(MKW_PSP_BOOT_TRACE)
        const auto* ctx = TryGetCpuContext();
        std::fprintf(stderr, "[psp gx] failed texture copy dst=%08x format=%x "
                             "source=%u,%u %ux%u output=%ux%u lr=%08x\n",
                     da, static_cast<unsigned>(copy.dstFormat), copy.srcLeft, copy.srcTop,
                     copy.srcWidth, copy.srcHeight, copy.dstWidth, copy.dstHeight,
                     ctx ? ctx->lr : 0);
#endif
        throw std::runtime_error("Unsupported PSP GX texture copy or invalid destination");
    }
    const auto size = GXGetTexBufferSize(copy.dstWidth, copy.dstHeight,
                                         copy.dstFormat, GX_FALSE, 0);
    GxNotifyDisplayListMemoryWrite(da, size);
    PspGx::MarkCopiedTexture(Memory::GetPointer(da, size), size);
    InvalidateEfbCopyDestinationsForRange(da, size);
    if (c && !PspGx::ClearAfterTextureCopy(copy.srcLeft, copy.srcTop,
                                          copy.srcWidth, copy.srcHeight))
        throw std::runtime_error("PSP GX render target could not be cleared");
}
PPC_NATIVE_OVERRIDE_VOID(8016fd74, GX__CopyTex_8016fd74, (uint32_t da, uint32_t c), (da, c));
