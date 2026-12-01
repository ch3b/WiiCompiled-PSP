#pragma once

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
#include "guest_abi/psp_dispatch_counters.h"
#include <cstdint>
#include <cstdio>
#include <pspkernel.h>

#if defined(MKW_PSP_MENU_RUNTIME_PROBE)
extern "C" void PspReportMenuRuntimeProbe(unsigned shown);
#endif

namespace PspMenuTiming {
struct Counter { uint32_t calls = 0, micros = 0; };
inline Counter gpuWait, decode, copy, scanout, callbacks, codeBankLoad, codeBankRead, codeBankReloc;
inline Counter sceneDraw, sectionUpdate, nativeDraw, geScanout, vblankWait, viSleep, modelPass;
inline uint32_t modelDraws = 0, modelSkips = 0;
inline Counter gxEnd, gxList, lytQuad;
inline uint32_t textureCacheHits = 0, textureCacheMisses = 0, textureCacheBytes = 0;
inline uint32_t resolveCalls = 0, resolveCacheHits = 0;
inline uint32_t bankCacheBytes = 0;

class Sample {
public:
    explicit Sample(Counter& counter) : counter_(counter), start_(sceKernelGetSystemTimeLow()) {}
    ~Sample() {
        ++counter_.calls;
        counter_.micros += sceKernelGetSystemTimeLow() - start_;
    }
private:
    Counter& counter_;
    uint32_t start_;
};

inline void Presented()
{
    static unsigned frames = 0;
    if (++frames % 15) return;
    const uint32_t now = sceKernelGetSystemTimeLow();
    static uint32_t previous = now;
    const uint32_t interval = now - previous;
    previous = now;
    const uint32_t displayIdle = vblankWait.micros + viSleep.micros;
    const uint32_t busy = interval >= displayIdle ? interval - displayIdle : 0;
    char line[768];
    const int totalFree = sceKernelTotalFreeMemSize();
    const int largestFree = sceKernelMaxFreeMemSize();
    std::snprintf(line, sizeof(line),
        "[display timing] shown=%u gpu=%u:%u decode=%u:%u cache=%u:%u:%u copy=%u scanout=%u code_bank=%u:%u read=%u:%u reloc=%u:%u resolve=%u:%u bank_cache_bytes=%u free_mem=%d:%d timing_polls=%u:%u scene_draw=%u:%u section_update=%u:%u native_draw=%u:%u gx_end=%u:%u gx_list=%u:%u lyt_quad=%u:%u vblank_wait=%u:%u vi_sleep=%u:%u model_pass=%u:%u model_draws=%u model_skips=%u guest_interval=%u guest_busy=%u ge_scanout=%u:%u\n",
        frames, gpuWait.calls, gpuWait.micros, decode.calls, decode.micros,
        textureCacheHits, textureCacheMisses, textureCacheBytes, copy.micros, scanout.micros,
        codeBankLoad.calls, codeBankLoad.micros, codeBankRead.calls, codeBankRead.micros,
        codeBankReloc.calls, codeBankReloc.micros, resolveCalls, resolveCacheHits,
        bankCacheBytes,
        totalFree, largestFree,
        callbacks.calls, callbacks.micros, sceneDraw.calls, sceneDraw.micros,
        sectionUpdate.calls, sectionUpdate.micros, nativeDraw.calls, nativeDraw.micros,
        gxEnd.calls, gxEnd.micros, gxList.calls, gxList.micros, lytQuad.calls, lytQuad.micros,
        vblankWait.calls, vblankWait.micros, viSleep.calls, viSleep.micros,
        modelPass.calls, modelPass.micros, modelDraws, modelSkips, interval, busy, geScanout.calls, geScanout.micros);
    std::fputs(line, stderr);
#if defined(MKW_PSP_COUNT_DISPATCH)
    auto& direct = PspDispatchCounters::direct;
    auto& indirectCall = PspDispatchCounters::indirectCall;
    auto& indirectJump = PspDispatchCounters::indirectJump;
    auto& directNative = PspDispatchCounters::directNative;
    std::snprintf(line, sizeof(line),
        "[psp menu dispatch] shown=%u direct=%u indirect_call=%u indirect_jump=%u direct_native=%u\n",
        frames, direct, indirectCall, indirectJump, directNative);
    std::fputs(line, stderr);
    direct = indirectCall = indirectJump = directNative = 0;
#endif
#if defined(MKW_PSP_MENU_RUNTIME_PROBE)
    PspReportMenuRuntimeProbe(frames);
#endif
    gpuWait = decode = copy = scanout = callbacks = codeBankLoad = codeBankRead = codeBankReloc = {};
    sceneDraw = sectionUpdate = nativeDraw = {};
    gxEnd = gxList = lytQuad = geScanout = vblankWait = viSleep = modelPass = {};
    modelDraws = modelSkips = 0;
    textureCacheHits = textureCacheMisses = resolveCalls = resolveCacheHits = 0;
}
}
#define PSP_TIME_SCOPE(counter) PspMenuTiming::Sample pspTimingSample(PspMenuTiming::counter)
#define PSP_TEXTURE_CACHE_HIT() (++PspMenuTiming::textureCacheHits)
#define PSP_TEXTURE_CACHE_MISS() (++PspMenuTiming::textureCacheMisses)
#define PSP_TEXTURE_CACHE_BYTES(value) (PspMenuTiming::textureCacheBytes = static_cast<uint32_t>(value))
#else
#define PSP_TIME_SCOPE(counter) ((void)0)
#define PSP_TEXTURE_CACHE_HIT() ((void)0)
#define PSP_TEXTURE_CACHE_MISS() ((void)0)
#define PSP_TEXTURE_CACHE_BYTES(value) ((void)0)
#endif
