#pragma once

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
#include <cstdint>
#include <cstdio>
#include <pspkernel.h>

namespace PspMenuTiming {
struct Counter { uint32_t calls = 0, micros = 0; };
inline Counter gpuWait, decode, copy, scanout, callbacks, codeBankLoad, codeBankRead, codeBankReloc;
inline Counter sceneDraw, sectionUpdate, nativeDraw;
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
    char line[512];
    const int totalFree = sceKernelTotalFreeMemSize();
    const int largestFree = sceKernelMaxFreeMemSize();
    std::snprintf(line, sizeof(line),
        "[display timing] shown=%u gpu=%u:%u decode=%u:%u cache=%u:%u:%u copy=%u scanout=%u code_bank=%u:%u read=%u:%u reloc=%u:%u resolve=%u:%u bank_cache_bytes=%u free_mem=%d:%d timing_polls=%u:%u scene_draw=%u:%u section_update=%u:%u native_draw=%u:%u gx_end=%u:%u gx_list=%u:%u lyt_quad=%u:%u\n",
        frames, gpuWait.calls, gpuWait.micros, decode.calls, decode.micros,
        textureCacheHits, textureCacheMisses, textureCacheBytes, copy.micros, scanout.micros,
        codeBankLoad.calls, codeBankLoad.micros, codeBankRead.calls, codeBankRead.micros,
        codeBankReloc.calls, codeBankReloc.micros, resolveCalls, resolveCacheHits,
        bankCacheBytes,
        totalFree, largestFree,
        callbacks.calls, callbacks.micros, sceneDraw.calls, sceneDraw.micros,
        sectionUpdate.calls, sectionUpdate.micros, nativeDraw.calls, nativeDraw.micros,
        gxEnd.calls, gxEnd.micros, gxList.calls, gxList.micros, lytQuad.calls, lytQuad.micros);
    std::fputs(line, stderr);
    gpuWait = decode = copy = scanout = callbacks = codeBankLoad = codeBankRead = codeBankReloc = {};
    sceneDraw = sectionUpdate = nativeDraw = {};
    gxEnd = gxList = lytQuad = {};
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
