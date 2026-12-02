#include "abi_bridge.h"
#include "fiber_manager.h"
#include "isa/big_endian.h"
#include "memory.h"
#include "pal_dol_layout.h"
#include "recomp_mod_loader.h"
#include "system_bridge.h"

#if defined(MKW_PSP_BANKED)
#include "hle_stubs.h"
#include "psp_code_banks.h"
#include "psp_gx_target.h"
#include "psp_framebuffer.h"
#include "psp_matrix_math.h"
#include "psp_ui_archives.h"
#if defined(MKW_PSP_QA_PERF)
#include "psp_menu_timing.h"
#include <psppower.h>
#endif
#include <algorithm>
extern "C" char _ftext[];
#endif

#if defined(MKW_PSP_BOOT_SAMPLER) || defined(MKW_PSP_QA_PERF)
#include <malloc.h>
#include <cstddef>
extern "C" void* sbrk(std::ptrdiff_t increment);
#endif
#if defined(MKW_PSP_BOOT_SAMPLER)
extern "C" void PspFlushBootEpilogue() noexcept;
#endif

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>
#include <pspdebug.h>
#include <pspkernel.h>
#include <pspsysmem.h>

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_BOOT_SAMPLER) || \
    (defined(MKW_PSP_BANKED) && defined(MKW_PSP_QA_PERF))
extern "C" int g_gxFrameCount;
#if defined(MKW_PSP_BOOT_SAMPLER)
extern "C" volatile uint32_t g_pspFiberSwitchPhase;
#endif
#endif

PSP_MODULE_INFO("WiiCompiled PSP", PSP_MODULE_USER, 0, 1);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(192);
// Leave a contiguous allocation pool outside newlib for kernel stacks and
// code banks that cannot fit into the fragmented application heap.
PSP_HEAP_SIZE_KB(-1024);

#if defined(MKW_PSP_BANKED)
extern "C" void PspOriginalGuestNew(CpuContext* ctx);
extern "C" void PspOriginalGuestNewAlignedArray(CpuContext* ctx);
extern "C" void PspOriginalGuestNewArray(CpuContext* ctx);
extern "C" void PspOriginalExpHeapAlloc(CpuContext* ctx);
extern "C" void PspOriginalMatrixConcat(CpuContext* ctx);
extern "C" void PspOriginalTextureBufferInit(CpuContext* ctx);
extern "C" void PspOriginalRipFromDisc(CpuContext* ctx);
extern "C" void PspOriginalDvdRipper(CpuContext* ctx);
extern "C" void PspOriginalArchiveLoad(CpuContext* ctx);
extern "C" void PspOriginalGameSceneDraw(CpuContext* ctx);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
extern "C" void PspOriginalLayoutResourceLookup(CpuContext* ctx);
#endif
#if defined(MKW_PSP_BOOT_TRACE)
extern "C" void PspOriginalLayoutBuild(CpuContext* ctx);
#endif
extern "C" void func_80229814(CpuContext* ctx);
extern "C" void func_80229D74(CpuContext* ctx);
extern "C" void func_80229E14(CpuContext* ctx);
extern "C" void PspOriginalMemAllocatorAlloc(CpuContext* ctx);
extern "C" void PspOriginalMemAllocatorFree(CpuContext* ctx);
extern "C" void PspOriginalHeapAlloc(CpuContext* ctx);
extern "C" void PspOriginalGradientTextureInit(CpuContext* ctx);
extern "C" void PspOriginalExpHeapCreate(CpuContext* ctx);
extern "C" void PspOriginalHomeMenuCreate(CpuContext* ctx);
extern "C" void PspOriginalExpAudioInit(CpuContext* ctx);
extern "C" void PspOriginalSoundHeapInit(CpuContext* ctx);
extern "C" void PspOriginalCreateSectionPages(CpuContext* ctx);
extern "C" void PspOriginalAddInitialLayers(CpuContext* ctx);
extern "C" void PspOriginalLicenseClick(CpuContext* ctx);
extern "C" void PspOriginalLicenseInit(CpuContext* ctx);
extern "C" void func_805BDBD4(CpuContext* ctx);
extern "C" void PspOriginalMiiSelectActivate(CpuContext* ctx);
extern "C" void PspOriginalMiiSelectClick(CpuContext* ctx);
extern "C" void PspOriginalMiiRenderInit(CpuContext* ctx);
extern "C" void PspOriginalMotionInit(CpuContext* ctx);
extern "C" void PspOriginalWiiConnect24SaveInit(CpuContext* ctx);
extern "C" void func_80622D08(CpuContext* ctx);
extern "C" void func_80524438(CpuContext* ctx);
extern "C" void func_80622DA0(CpuContext* ctx);
extern "C" void func_806024B0(CpuContext* ctx);
extern "C" void func_805ECF2C(CpuContext* ctx);
extern "C" void PspOriginalGrandPrixClassBack(CpuContext* ctx);
extern "C" void PspOriginalLoadNextMenuPage(CpuContext* ctx);
extern "C" void PspOriginalLoadNextMenuPageWithDelay(CpuContext* ctx);
extern "C" void PspOriginalSectionUpdate(CpuContext* ctx);
extern "C" void PspOriginalModelRendererInit(CpuContext* ctx);
extern "C" void func_80226C90(CpuContext* ctx);
extern "C" void func_8051BED0(CpuContext* ctx);
extern "C" void func_8081FCEC(CpuContext* ctx);
extern "C" int32_t WPADInit_HLE();

// Route static guest calls to the same PSP backend as indirect WPAD calls.
extern "C" void func_801BF5C4(CpuContext* ctx)
{
    ctx->gpr[3] = static_cast<uint32_t>(WPADInit_HLE());
}

namespace {
constexpr uint32_t kSilentSceneSoundHeapSize = 384 * 1024;
constexpr uint32_t kSceneRuntimePoolSize = 1024 * 1024;
constexpr uint32_t kMaxGrandPrixLayoutOverflowSize = 512 * 1024;
uint32_t g_sceneRuntimePool = 0;
bool g_raceResourcesLoading = false;
#if defined(MKW_PSP_QA_PERF)
struct RaceTrace {
    CpuContext* volatile* activeCpu;
    const volatile uint32_t* translatedAddress;
    unsigned samples;
};

int TraceRace(SceSize bytes, void* data)
{
    if (bytes != sizeof(RaceTrace)) return 1;
    const auto trace = *static_cast<const RaceTrace*>(data);
    for (unsigned sample = 0; sample < trace.samples; ++sample) {
        sceKernelDelayThread(1000000);
        const volatile CpuContext* cpu = *trace.activeCpu;
        if (!cpu) continue;
        const uint32_t sp = cpu->gpr[1];
        uint32_t frame = sp;
        uint32_t returns[4]{};
        for (uint32_t& address : returns) {
            uint32_t parent;
            if (!Memory::TryRead32(frame, parent) || parent <= frame ||
                parent > UINT32_MAX - 4 || !Memory::TryRead32(parent + 4, address))
                break;
            frame = parent;
        }
        uint32_t runningThread = 0;
        Memory::TryRead32(0x800000e4u, runningThread);
        const uint32_t active = *trace.translatedAddress;
        const uint32_t lr = cpu->lr;
        char line[240];
        std::snprintf(line, sizeof(line),
                      "[psp race trace] frame=%d active=%08x lr=%08x sp=%08x thread=%08x r3=%08x returns=%08x,%08x,%08x,%08x\n",
                      g_gxFrameCount, active, lr, sp, runningThread,
                      cpu->gpr[3], returns[0], returns[1], returns[2], returns[3]);
        std::fputs(line, stderr);
    }
    sceKernelExitDeleteThread(0);
    return 0;
}

void StartRaceTrace()
{
    static bool started = false;
    if (started) return;
    auto* marker = std::fopen("qa-race-trace", "rb");
    if (!marker) return;
    std::fclose(marker);
    unsigned samples = 120;
    if (auto* longTrace = std::fopen("qa-race-trace-long", "rb")) {
        std::fclose(longTrace);
        samples = 480;
    }
    RaceTrace trace{&g_currentCpuContext, &RecompMod::g_currentTranslatedExecutionAddress, samples};
    const SceUID tracer = sceKernelCreateThread("WiiRaceTrace", TraceRace, 0x18, 16 * 1024,
                                              PSP_THREAD_ATTR_USER, nullptr);
    if (tracer < 0) return;
    if (sceKernelStartThread(tracer, sizeof(trace), &trace) < 0) {
        sceKernelDeleteThread(tracer);
        return;
    }
    started = true;
}
#endif
uint32_t g_raceMem1Heap = 0;
uint32_t g_raceMem2Heap = 0;
uint32_t g_raceModelFallbackHeap = 0;
uint32_t g_grandPrixLayoutOverflow = 0;
uint32_t g_grandPrixLayoutOverflowSize = 0;
bool g_enterGrandPrix = false;
uint32_t g_deferredSection = 0;
uint32_t g_deferredPage = 0;
uint32_t g_deferredPreviousPage = 0;

bool IsLicenseSection(uint32_t sectionId)
{
    return sectionId >= 0x3f && sectionId <= 0x43;
}

void BindPspPlayerOne(CpuContext& call)
{
    const uint32_t menuData = Memory::Read32(0x809c1e38u);
    const uint32_t inputManager = Memory::Read32(0x809bd70cu);
    if (!menuData || !inputManager) return;

    // Bind PSP's wired GameCube pad to HUD player one as the title does.
    Memory::Write8(menuData + 0x3a, 1);
    Memory::Write8(menuData + 0x3b, 0x24);
    call.gpr[3] = inputManager;
    call.gpr[4] = 0;
    call.gpr[5] = 3;
    call.gpr[6] = 0;
    func_80524438(&call);
}

uint32_t RootMem1Heap(uint32_t sda)
{
    // EGG::SceneManager::createScene publishes its two scene heaps in SDA.
    for (const uint32_t offset : {23804u, 23800u}) {
        const uint32_t heap = Memory::Read32(sda - offset);
        if (heap >= 0x80000000u && heap < 0x81800000u) return heap;
    }
    return 0;
}

void ReadRaceWorkingHeaps(const CpuContext& ctx)
{
    if (!g_raceResourcesLoading || g_raceMem2Heap) return;
    CpuContext scene = ctx;
    func_8051BED0(&scene);
    if (!scene.gpr[3]) return;
    const uint32_t mem1 = Memory::Read32(scene.gpr[3] + 0xc94);
    const uint32_t mem2 = Memory::Read32(scene.gpr[3] + 0xc98);
    if (mem1 < 0x80000000u || mem1 >= 0x81800000u ||
        mem2 < 0x90000000u || mem2 >= 0x94000000u) return;
    g_raceMem1Heap = mem1;
    g_raceMem2Heap = mem2;
    if (!g_raceModelFallbackHeap) g_raceModelFallbackHeap = g_sceneRuntimePool;
#if defined(MKW_PSP_BOOT_TRACE)
    std::fprintf(stderr, "[psp race] working heaps mem1=%08x mem2=%08x\n", mem1, mem2);
#endif
}

bool TryRootMem1Allocation(CpuContext* ctx)
{
    const uint32_t heap = RootMem1Heap(ctx->gpr[13]);
    if (!heap) return false;
    const uint32_t size = ctx->gpr[3];
    ctx->gpr[4] = 4;
    ctx->gpr[5] = heap;
    func_80229814(ctx);
    if (ctx->gpr[3]) return true;
    ctx->gpr[3] = size;
    return false;
}
}

extern "C" void func_80229DCC(CpuContext* ctx)
{
    const uint32_t size = ctx->gpr[3];
    const bool rootInstance = (ctx->lr == 0x806ffd0cu && size == 16) || // Audio requester
                              (ctx->lr == 0x805af434u && size == 20) || // Scene manager creator
                              (ctx->lr == 0x80523160u && size == 16732) || // Input::Manager
                              (ctx->lr == 0x8051d500u && size == 692) || // HOME Menu manager
                              (ctx->lr == 0x80634ed8u && size == 1296) || // Section manager
                              (ctx->lr >= 0x805d14a4u && ctx->lr <= 0x805d173cu && size == 36); // FontMgr::Init
    if (rootInstance && TryRootMem1Allocation(ctx)) return;
    PspOriginalGuestNew(ctx);
}

extern "C" void func_8051D4D4(CpuContext* ctx)
{
    // HOME Menu reads, decompresses and frees its temporary archives using
    // the same heap passed to its constructor.
    if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[3] = heap;
    PspOriginalHomeMenuCreate(ctx);
}

extern "C" void func_80229814(CpuContext* ctx)
{
    const uint32_t size = ctx->gpr[3];
    const bool startupAllocation = ((ctx->lr == 0x8022d5c4u || ctx->lr == 0x8022d6c8u) && size == 20) ||
                                   (ctx->lr == 0x80009da0u && size == 16) || // Parameters
                                   (ctx->lr == 0x802430d8u && size == 56) || // Gradient allocator
                                   (ctx->lr == 0x805fa07cu && size == 48);   // Mii group slots
    if (startupAllocation) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[5] = heap;
    }
    PspOriginalHeapAlloc(ctx);
}

namespace {
// PSP-native fast path for the original paired-single 3x4 affine concat.
// Snapshot both operands before writing so in-place aliases are supported.
bool PspFastMatrixConcat(CpuContext* ctx)
{
    if (ctx->gqr[0] != 0) return false;
    constexpr uint32_t kIdentityAddress = 0x80385a08u;
    auto* lhs = Memory::GetPointer(ctx->gpr[3], 48);
    auto* rhs = Memory::GetPointer(ctx->gpr[4], 48);
    auto* out = Memory::GetPointer(ctx->gpr[5], 48);
    auto* identity = Memory::GetPointer(kIdentityAddress, 8);
    if (!lhs || !rhs || !out || !identity) return false;

#if defined(MKW_PSP_QA_PERF)
    static const bool cacheEnabled = [] {
        auto* file = std::fopen("qa-cache-matrix", "rb");
        if (file) std::fclose(file);
        return file != nullptr;
    }();
    PspMatrix::ConcatCache::Entry* cached = nullptr;
    if (cacheEnabled && !g_raceResourcesLoading) {
        static PspMatrix::ConcatCache cache;
        static uint32_t calls = 0, hits = 0;
        const uint32_t mode = MkwGetHostFpControl() & 0x01000003u;
        cached = &cache.Lookup(lhs, rhs);
        const bool hit = cached->Matches(mode, lhs, rhs, identity);
        hits += hit;
        if (++calls % 2048 == 0) {
            char line[100];
            std::snprintf(line, sizeof(line), "[psp matrix cache] calls=%u hits=%u\n", calls, hits);
            std::fputs(line, stderr);
        }
        if (hit) {
            std::memcpy(out, cached->result.data(), cached->result.size());
            ctx->gpr[6] = kIdentityAddress;
            return true;
        }
        // Save the operands before any output store, including in-place calls.
        cached->RememberInputs(mode, lhs, rhs, identity);
    }
#endif
    float a[12], b[12];
    auto readFloat = [](const uint8_t* p) {
        const uint32_t bits = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
                              (uint32_t(p[2]) << 8) | uint32_t(p[3]);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    };
    for (unsigned i = 0; i < 12; ++i) {
        a[i] = readFloat(lhs + i * 4);
        b[i] = readFloat(rhs + i * 4);
    }
    const float unit[2] = {readFloat(identity), readFloat(identity + 4)};

    float result[12];
    for (unsigned row = 0; row < 3; ++row) {
        const unsigned ai = row * 4;
        for (unsigned col = 0; col < 4; ++col) {
            float sum = b[col] * a[ai];
            sum = PspMatrix::AccumulateProduct(b[4 + col], a[ai + 1], sum);
            sum = PspMatrix::AccumulateProduct(b[8 + col], a[ai + 2], sum);
            if (col >= 2) sum = PspMatrix::AccumulateProduct(unit[col & 1], a[ai + 3], sum);
            result[ai + col] = sum;
        }
    }
    for (unsigned i = 0; i < 12; ++i) {
        uint32_t bits;
        std::memcpy(&bits, &result[i], sizeof(bits));
        out[i * 4] = static_cast<uint8_t>(bits >> 24);
        out[i * 4 + 1] = static_cast<uint8_t>(bits >> 16);
        out[i * 4 + 2] = static_cast<uint8_t>(bits >> 8);
        out[i * 4 + 3] = static_cast<uint8_t>(bits);
    }
#if defined(MKW_PSP_QA_PERF)
    if (cached) std::memcpy(cached->result.data(), out, cached->result.size());
#endif
    ctx->gpr[6] = kIdentityAddress;
    return true;
}
} // namespace

extern "C" void func_80199D64(CpuContext* ctx)
{
#if defined(MKW_PSP_QA_PERF) && !defined(MKW_PSP_BOOT_TRACE)
    static const bool profileMatrix = [] {
        auto* file = std::fopen("qa-profile-matrix", "rb");
        if (file) std::fclose(file);
        return file != nullptr;
    }();
    if (!profileMatrix) {
        if (!PspFastMatrixConcat(ctx)) PspOriginalMatrixConcat(ctx);
        return;
    }
#endif
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    static unsigned windowCalls = 0;
    static unsigned windowFast = 0;
    static unsigned windowFallback = 0;
    static unsigned windowFastSamples = 0;
    static unsigned windowFallbackSamples = 0;
    static uint64_t windowFastMicros = 0;
    static uint64_t windowFallbackMicros = 0;
    const bool sample = (windowCalls & 15u) == 0;
    const uint64_t start = sample ? sceKernelGetSystemTimeWide() : 0;
    const bool fast = PspFastMatrixConcat(ctx);
    if (fast) {
        ++windowFast;
        if (sample) {
            windowFastMicros += sceKernelGetSystemTimeWide() - start;
            ++windowFastSamples;
        }
    } else {
        const uint64_t fallbackStart = sample ? sceKernelGetSystemTimeWide() : 0;
        PspOriginalMatrixConcat(ctx);
        ++windowFallback;
        if (sample) {
            windowFallbackMicros += (fallbackStart - start) +
                                   (sceKernelGetSystemTimeWide() - fallbackStart);
            ++windowFallbackSamples;
        }
    }
    if (++windowCalls == 512) {
        std::fprintf(stderr,
                     "[psp matrix] frame=%d calls=%u samples=%u fast=%u fast_avg_us=%llu fallback=%u fallback_avg_us=%llu\n",
                     g_gxFrameCount, windowCalls, windowFastSamples + windowFallbackSamples, windowFast,
                     static_cast<unsigned long long>(windowFastSamples ? windowFastMicros / windowFastSamples : 0),
                     windowFallback,
                     static_cast<unsigned long long>(windowFallbackSamples ? windowFallbackMicros / windowFallbackSamples : 0));
        windowCalls = windowFast = windowFallback = 0;
        windowFastSamples = windowFallbackSamples = 0;
        windowFastMicros = windowFallbackMicros = 0;
    }
#else
    if (!PspFastMatrixConcat(ctx)) PspOriginalMatrixConcat(ctx);
#endif
}
PPC_NATIVE_OVERRIDE_VOID(80199D64, func_80199D64, (CpuContext* ctx), (ctx));

extern "C" void func_80541A70(CpuContext*)
{
    // Offline Grand Prix loads the course synchronously on scene entry.
    // Leave the loader's constructor-initialized pointers empty.
}
PPC_NATIVE_OVERRIDE_VOID(80541A70, func_80541A70, (CpuContext* ctx), (ctx));

extern "C" void func_805419AC(CpuContext* ctx)
{
    // The next course will use the normal uncached path when the race ends.
    ctx->gpr[3] = 0;
}
PPC_NATIVE_OVERRIDE_VOID(805419AC, func_805419AC, (CpuContext* ctx), (ctx));

extern "C" void func_8051BC78(CpuContext* ctx)
{
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    if (PspGx::SkipQaMenuFrame()) return;
#endif
#if defined(MKW_PSP_QA_PERF)
    PSP_TIME_SCOPE(sceneDraw);
#endif
    PspOriginalGameSceneDraw(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(8051BC78, func_8051BC78, (CpuContext* ctx), (ctx));

extern "C" void PspSkipOutlineEffect(CpuContext*)
{
    // The PSP scratch pool cannot hold the Wii outline capture passes.
    // The minimap still draws its base image and racer markers.
}
extern "C" void func_8023E90C(CpuContext* ctx) { PspSkipOutlineEffect(ctx); }
extern "C" void func_8023EF90(CpuContext* ctx) { PspSkipOutlineEffect(ctx); }
PPC_NATIVE_OVERRIDE_VOID(8023E90C, PspSkipOutlineEffect, (CpuContext* ctx), (ctx));
PPC_NATIVE_OVERRIDE_VOID(8023EF90, PspSkipOutlineEffect, (CpuContext* ctx), (ctx));

extern "C" void func_807E0028(CpuContext*)
{
    // Skip the minimap's offscreen 3D render. The racing camera and
    // world scene still use their normal draw path.
}
PPC_NATIVE_OVERRIDE_VOID(807E0028, func_807E0028, (CpuContext* ctx), (ctx));

extern "C" void func_8077318C(CpuContext* ctx)
{
    // Keep the base course model without generating a custom Mii texture.
    func_8081FCEC(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(8077318C, func_8077318C, (CpuContext* ctx), (ctx));

extern "C" void PspOriginalModelPlayAnm(CpuContext* ctx);
extern "C" void func_805573CC(CpuContext* ctx)
{
    const uint32_t transformator = ctx->gpr[3];
    const uint32_t holder = transformator ? Memory::Read32(transformator + 0x20) : 0;
    if (g_raceResourcesLoading && !holder) return;
    PspOriginalModelPlayAnm(ctx);
}

extern "C" void func_808205DC(CpuContext*)
{
    // Course-object shadows duplicate scene models and animation state.
    // Preserve the object's normal model and collision paths.
}
PPC_NATIVE_OVERRIDE_VOID(808205DC, func_808205DC, (CpuContext* ctx), (ctx));

extern "C" void func_80243080(CpuContext* ctx)
{
    // Keep one full-size scratch surface for EGG post-processing on PSP.
    constexpr uint32_t palScratchSurfaceSize = 608 * 456 * 4;
    if (ctx->gpr[3] == 3 * palScratchSurfaceSize) ctx->gpr[3] = palScratchSurfaceSize;
    PspOriginalTextureBufferInit(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80243080, func_80243080, (CpuContext* ctx), (ctx));

extern "C" void func_80226AC8(CpuContext* ctx)
{
    constexpr uint32_t sceneArchiveHeapReturn = 0x8051acf4u;
    constexpr uint32_t raceSoundHeapReturn = 0x805542dcu;
    if (ctx->lr == sceneArchiveHeapReturn) {
        g_raceResourcesLoading = false;
        g_raceMem1Heap = 0;
        g_raceMem2Heap = 0;
    }
    // RootScene's Wii audio reservation races the menu settings loader.
    // Use the existing allocation-failure path on every silent PSP boot.
    if (ctx->lr == 0x80542e60u && ctx->gpr[3] == 6 * 1024 * 1024 + 256) {
        ctx->gpr[3] = 0;
        return;
    }
    // MenuScene and RaceScene create a child heap for audio groups. Match
    // the smaller budget used by SoundHeapMgr::Initialize below.
    if (ctx->lr == raceSoundHeapReturn) {
        // RaceScene sets up its two working heaps before creating the sound heap.
        ReadRaceWorkingHeaps(*ctx);
    }
    if (ctx->lr == 0x805551b0u || ctx->lr == raceSoundHeapReturn) {
        ctx->gpr[3] = kSilentSceneSoundHeapSize + 256;
        if (g_sceneRuntimePool) ctx->gpr[4] = g_sceneRuntimePool;
    }
    const uint32_t sda = ctx->gpr[13];
    const bool sceneHeap = ctx->lr == 0x8023b168u || ctx->lr == 0x8023b188u ||
                           ctx->lr == 0x8023b1a4u;
    if (sceneHeap && ctx->gpr[3] == UINT32_MAX) {
        const uint32_t mem1 = RootMem1Heap(sda);
        const uint32_t first = Memory::Read32(sda - 23804u);
        const uint32_t second = Memory::Read32(sda - 23800u);
        const uint32_t mem2 = first == mem1 ? second : first;
        if (mem1 && mem2 >= 0x90000000u && mem2 < 0x90c00000u &&
            (ctx->gpr[4] == mem1 || ctx->gpr[4] == mem2)) {
            CpuContext query = *ctx;
            query.gpr[3] = mem2;
            query.gpr[4] = 4;
            func_80226C90(&query);
            if (query.gpr[3] < 256) {
                // The scene creates two heaps in sequence, in either region order.
                ctx->gpr[4] = mem1;
                if (ctx->lr == 0x8023b168u) {
                    query.gpr[3] = mem1;
                    query.gpr[4] = 4;
                    func_80226C90(&query);
                    ctx->gpr[3] = (query.gpr[3] / 2) & ~31u;
                }
            }
        }
    }
    PspOriginalExpHeapCreate(ctx);
}

extern "C" void func_80218A64(CpuContext* ctx)
{
    if (ctx->lr == 0x8022d674u || ctx->lr == 0x8022d700u) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[4] = heap;
    }
    if (g_raceResourcesLoading && ctx->lr == 0x80236328u) {
        // This race gradient writes and flushes 512 bytes unconditionally.
        // A failed allocation aliases guest low memory through address zero.
        constexpr uint32_t gradientBytes = 512;
        constexpr uint32_t textureAlignment = 32;
        ReadRaceWorkingHeaps(*ctx);
        uint32_t selected = 0;
        for (uint32_t heap : {ctx->gpr[4], g_sceneRuntimePool, g_raceMem2Heap}) {
            if (!heap || !Memory::Contains(heap, 0x1e) ||
                (Memory::Read16(heap + 0x1c) & 1))
                continue;
            CpuContext query = *ctx;
            CpuContextScope scope(&query);
            query.gpr[3] = heap;
            query.gpr[4] = textureAlignment;
            func_80226C90(&query);
            if (query.gpr[3] >= gradientBytes) {
                selected = heap;
                break;
            }
        }
        if (!selected) throw std::runtime_error("No PSP race heap can fit the gradient texture");
        ctx->gpr[4] = selected;
#if defined(MKW_PSP_QA_PERF)
        char line[112];
        std::snprintf(line, sizeof(line), "[psp race] gradient texture heap=%08x bytes=%u\n",
                      selected, gradientBytes);
        std::fputs(line, stderr);
#endif
    }
    PspOriginalGradientTextureInit(ctx);
}

extern "C" void func_80229DF0(CpuContext* ctx)
{
    if (ctx->lr == 0x805fa234u && g_sceneRuntimePool) {
        ctx->gpr[4] = 4;
        ctx->gpr[5] = g_sceneRuntimePool;
        func_80229814(ctx);
        return;
    }
    // Text::GameFont::Init owns the font data until the font is destroyed.
    if ((ctx->lr == 0x805d1240u || ctx->lr == 0x805fa234u) && TryRootMem1Allocation(ctx)) return;
    PspOriginalGuestNewArray(ctx);
}

extern "C" void func_80229E04(CpuContext* ctx)
{
    constexpr uint32_t layoutArchiveLinksReturn = 0x805e87dcu;
    const bool raceAnimationSlots = g_raceResourcesLoading && ctx->gpr[3] == 20 &&
        (ctx->lr == 0x805557d0u || ctx->lr == 0x805557f0u);
    if (raceAnimationSlots) {
        // ModelTransformator immediately initializes both slot arrays.
        // Allocate from scene-owned MEM2 if its model heap is full.
        CpuContext fallback = *ctx;
        PspOriginalGuestNewAlignedArray(ctx);
        if (ctx->gpr[3]) return;
        ReadRaceWorkingHeaps(fallback);
        const uint32_t fallbackHeap = g_raceModelFallbackHeap ? g_raceModelFallbackHeap : g_raceMem2Heap;
        if (!fallbackHeap) return;
        fallback.gpr[4] = fallbackHeap;
        CpuContextScope scope(&fallback);
        PspOriginalGuestNewAlignedArray(&fallback);
        ctx->gpr[3] = fallback.gpr[3];
#if defined(MKW_PSP_BOOT_TRACE)
        std::fprintf(stderr, "[psp race] animation slots fallback heap=%08x result=%08x\n",
                     fallbackHeap, ctx->gpr[3]);
#endif
        return;
    }
    if (ctx->lr == layoutArchiveLinksReturn) {
        const CpuContext request = *ctx;
        PspOriginalGuestNewAlignedArray(ctx);
        if (ctx->gpr[3]) return;

        // Each archive owns a link in this array. Attaching a null link
        // overwrites the list head and tail, then the resource lookup loops.
        // All fallback heaps use the guest allocator so delete[] can find
        // the owning heap and release the array with the scene.
        ReadRaceWorkingHeaps(request);
        const uint32_t originalHeap = request.gpr[4];
        for (const uint32_t heap : {g_sceneRuntimePool, g_raceMem2Heap, g_raceMem1Heap}) {
            if (!heap || heap == originalHeap || !Memory::Contains(heap, 0x1e) ||
                (Memory::Read16(heap + 0x1c) & 1))
                continue;
            CpuContext fallback = request;
            fallback.gpr[4] = heap;
            CpuContextScope scope(&fallback);
            PspOriginalGuestNewAlignedArray(&fallback);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
            char line[144];
            std::snprintf(line, sizeof(line),
                          "[psp layout] archive links fallback bytes=%u heap=%08x result=%08x\n",
                          request.gpr[3], heap, fallback.gpr[3]);
            std::fputs(line, stderr);
#endif
            if (fallback.gpr[3]) {
                ctx->gpr[3] = fallback.gpr[3];
                return;
            }
        }
        throw std::runtime_error("No PSP scene heap can allocate required layout archive links");
    }
    const bool homeMenuBuffer = (ctx->lr == 0x8051d804u && ctx->gpr[3] == 512 * 1024) ||
                                (ctx->lr == 0x8051d84cu && ctx->gpr[3] == 0x18700u);
    const bool miiGroupBuffer = ctx->lr == 0x805fa07cu || ctx->lr == 0x805fa1dcu;
    if (miiGroupBuffer && g_sceneRuntimePool) {
        ctx->gpr[4] = g_sceneRuntimePool;
    } else if (homeMenuBuffer || miiGroupBuffer) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[4] = heap;
    }
    PspOriginalGuestNewAlignedArray(ctx);
}

extern "C" void func_80199B98(CpuContext* ctx)
{
    const uint32_t allocator = ctx->gpr[3];
    const uint32_t bytes = ctx->gpr[4];
    const bool isLayout = g_sceneRuntimePool && allocator &&
                          allocator == Memory::Read32(ctx->gpr[13] - 0x6a90);
    const bool isCharacterBlend = g_sceneRuntimePool && allocator &&
                                  ctx->lr == 0x8005c08cu && bytes <= 4096;
    bool isRaceModel = false;
    if (g_raceResourcesLoading && allocator && bytes) {
        const uint32_t callbacks = Memory::Read32(allocator);
        const uint32_t memHeap = Memory::Read32(allocator + 4);
        // NW4R model and animation factories share the MEM ExpHeap allocator.
        // Unit, frame and custom allocators retain their original ownership.
        isRaceModel = callbacks && Memory::Read32(callbacks) == 0x80199b58u &&
            memHeap >= 0x80000000u && memHeap < 0x81800000u;
    }
    PspOriginalMemAllocatorAlloc(ctx);
    if (isRaceModel && !ctx->gpr[3]) ReadRaceWorkingHeaps(*ctx);
    if (isRaceModel && !ctx->gpr[3]) {
        const CpuContext request = *ctx;
        uint32_t previousHeap = 0;
        for (uint32_t heap : {g_raceModelFallbackHeap, g_raceMem2Heap}) {
            if (!heap || heap == previousHeap) continue;
            previousHeap = heap;
            CpuContext attempt = request;
            attempt.gpr[3] = bytes;
            attempt.gpr[4] = 32;
            attempt.gpr[5] = heap;
            CpuContextScope scope(&attempt);
            func_80229814(&attempt);
            ctx->gpr[3] = attempt.gpr[3];
            if (ctx->gpr[3]) break;
        }
#if defined(MKW_PSP_BOOT_TRACE)
        std::fprintf(stderr, "[psp race] model animation fallback bytes=%u result=%08x\n",
                     bytes, ctx->gpr[3]);
#endif
        if (ctx->gpr[3]) return;
    }
    if ((!isLayout && !isCharacterBlend) || ctx->gpr[3] || !bytes) return;

    // A missing pane or character blend can leave a null object in a
    // translated list. Use the shared reserve for these specific allocations.
    ctx->gpr[3] = bytes;
    ctx->gpr[4] = 4;
    ctx->gpr[5] = g_sceneRuntimePool;
    func_80229814(ctx);
    if (!ctx->gpr[3] && isLayout && g_grandPrixLayoutOverflow) {
        ctx->gpr[3] = bytes;
        ctx->gpr[4] = 4;
        ctx->gpr[5] = g_grandPrixLayoutOverflow;
        func_80229814(ctx);
    }
#if defined(MKW_PSP_BOOT_TRACE)
    static bool logged = false;
    if (isCharacterBlend || !logged || !ctx->gpr[3]) {
        logged = true;
        std::fprintf(stderr, "[psp] %s allocation fallback bytes=%u result=%08x\n",
                     isCharacterBlend ? "character blend" : "layout pane", bytes, ctx->gpr[3]);
    }
#endif
}
PPC_NATIVE_OVERRIDE_VOID(80199B98, func_80199B98, (CpuContext* ctx), (ctx));

extern "C" void func_80199BA8(CpuContext* ctx)
{
    const uint32_t pointer = ctx->gpr[4];
    const bool inRuntimePool = g_sceneRuntimePool && pointer > g_sceneRuntimePool &&
                               pointer - g_sceneRuntimePool < kSceneRuntimePoolSize;
    const bool inMenuOverflow = g_grandPrixLayoutOverflow && pointer > g_grandPrixLayoutOverflow &&
                                pointer - g_grandPrixLayoutOverflow < g_grandPrixLayoutOverflowSize;
    const uint32_t allocator = ctx->gpr[3];
    const bool crossRegionRaceAllocation = g_raceMem2Heap && pointer >= 0x90000000u &&
        pointer < 0x94000000u && allocator && Memory::Read32(allocator + 4) >= 0x80000000u &&
        Memory::Read32(allocator + 4) < 0x81800000u;
    if (crossRegionRaceAllocation || inRuntimePool || (inMenuOverflow &&
                         ctx->gpr[3] == Memory::Read32(ctx->gpr[13] - 0x6a90))) {
        ctx->gpr[3] = pointer;
        func_80229E14(ctx);
        return;
    }
    PspOriginalMemAllocatorFree(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80199BA8, func_80199BA8, (CpuContext* ctx), (ctx));

extern "C" void func_80226C04(CpuContext* ctx)
{
    if (ctx->lr == 0x80226b38u && ctx->gpr[3] == 0x9011299cu &&
        ctx->gpr[4] == 6 * 1024 * 1024 + 256) {
        // Also cover calls into the translated heap constructor whose
        // direct entry does not pass through the PSP constructor override.
        ctx->gpr[3] = 0;
        return;
    }
    const uint32_t heap = ctx->gpr[3];
    const uint32_t bytes = ctx->gpr[4];
    const uint32_t caller = ctx->lr;
#if defined(MKW_PSP_QA_PERF)
    if (g_raceResourcesLoading && caller == 0x80556bacu && bytes == 32) {
        uint32_t handle = 0, tag = 0, heapStart = 0, heapEnd = 0;
        uint32_t firstFree = 0, lastFree = 0, nextFree = 0, freeSize = 0;
        if (Memory::Contains(heap, 20)) Memory::TryRead32(heap + 16, handle);
        if (Memory::Contains(handle, 68)) {
            Memory::TryRead32(handle, tag);
            Memory::TryRead32(handle + 24, heapStart);
            Memory::TryRead32(handle + 28, heapEnd);
            Memory::TryRead32(handle + 60, firstFree);
            Memory::TryRead32(handle + 64, lastFree);
        }
        if (firstFree >= 0x80000000u && Memory::Contains(firstFree, 16)) {
            Memory::TryRead32(firstFree + 4, freeSize);
            Memory::TryRead32(firstFree + 12, nextFree);
        }
        static unsigned records = 0;
        const bool suspect = firstFree && (firstFree < heapStart || firstFree >= heapEnd ||
            (nextFree && (nextFree < heapStart || nextFree >= heapEnd)));
        if (records++ < 8 || suspect) {
            char line[225];
            std::snprintf(line, sizeof(line),
                          "[psp model heap] heap=%08x handle=%08x tag=%08x range=%08x-%08x first=%08x tail=%08x size=%08x next=%08x align=%u\n",
                          heap, handle, tag, heapStart, heapEnd, firstFree, lastFree,
                          freeSize, nextFree, ctx->gpr[5]);
            std::fputs(line, stderr);
        }
    }
#endif
    // EGG operator delete frees through the pointer's owning heap.
    // Keep overflow inside the same scene so bulk teardown also reclaims it.
    constexpr uint32_t defaultNewAllocReturn = 0x802299fcu;
    constexpr uint32_t explicitNewAllocReturn = 0x802299d4u;
    uint32_t allocationSite = 0;
    if (caller == explicitNewAllocReturn) {
        uint32_t parent;
        const uint32_t frame = ctx->gpr[1];
        if (Memory::TryRead32(frame, parent) && parent > frame && parent <= UINT32_MAX - 4)
            Memory::TryRead32(parent + 4, allocationSite);
    }

    const bool controllerAllocation = g_raceResourcesLoading &&
        ((allocationSite == 0x8055de7cu && bytes == 0x44) ||
         (allocationSite == 0x8055ded8u && bytes == 0x3c));
    uint32_t overflowHeap = 0;
    if (controllerAllocation) {
        // ModelDirector stores the constructor result and immediately uses it.
        // Its small model heap can be full while the scene reserve has room.
        ReadRaceWorkingHeaps(*ctx);
        overflowHeap = g_raceModelFallbackHeap ? g_raceModelFallbackHeap : g_raceMem2Heap;
    } else if (bytes && g_raceMem1Heap && heap == g_raceMem1Heap &&
               (caller == defaultNewAllocReturn ||
                (allocationSite >= 0x80555750u && allocationSite < 0x805571a4u) ||
                allocationSite == 0x8055bdb4u)) {
        overflowHeap = g_raceMem2Heap;
    }
    const auto eligible = [heap](uint32_t candidate) {
        return candidate && candidate != heap && Memory::Contains(candidate, 0x1e) &&
            !(Memory::Read16(candidate + 0x1c) & 1);
    };
    const uint32_t secondHeap = controllerAllocation && overflowHeap != g_raceMem2Heap
        ? g_raceMem2Heap : 0;
    const bool canUseOverflow = eligible(overflowHeap) || eligible(secondHeap);
    CpuContext fallback;
    if (canUseOverflow) fallback = *ctx;
#if defined(MKW_PSP_BOOT_TRACE)
    if (g_enterGrandPrix && heap && (Memory::Read16(heap + 0x1c) & 1)) {
        std::fprintf(stderr, "[psp menu] locked allocation heap=%08x caller=%08x bytes=%u\n",
                     heap, caller, bytes);
    }
#endif
    // Reserve guest MEM2 for the Wii archives that need it. The Mii
    // manager's working buffer can live in the root scene's MEM1 heap.
    constexpr uint32_t miiWorkAllocationReturn = 0x80526e40u;
    if (ctx->lr == miiWorkAllocationReturn && ctx->gpr[4] == 0x65f20u) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[3] = heap;
    }
    PspOriginalExpHeapAlloc(ctx);
    if (!ctx->gpr[3] && canUseOverflow) {
        for (uint32_t candidate : {overflowHeap, secondHeap}) {
            if (!eligible(candidate)) continue;
            CpuContext attempt = fallback;
            attempt.gpr[3] = candidate;
            CpuContextScope scope(&attempt);
            PspOriginalExpHeapAlloc(&attempt);
            ctx->gpr[3] = attempt.gpr[3];
#if defined(MKW_PSP_BOOT_TRACE)
            static unsigned logged = 0;
            if (controllerAllocation || logged++ < 8)
                std::fprintf(stderr, "[psp race] scene heap overflow site=%08x heap=%08x bytes=%u result=%08x\n",
                             allocationSite, candidate, bytes, ctx->gpr[3]);
#endif
            if (ctx->gpr[3]) break;
        }
    }
#if defined(MKW_PSP_BOOT_TRACE)
    static unsigned menuHeapFailures = 0;
    if (g_enterGrandPrix && !ctx->gpr[3] && menuHeapFailures++ < 24) {
        std::fprintf(stderr, "[psp menu] allocation failed heap=%08x caller=%08x bytes=%u\n",
                     heap, caller, bytes);
        uint32_t frame = ctx->gpr[1];
        for (unsigned level = 0; level < 3; ++level) {
            uint32_t parent, parentReturn;
            if (!Memory::TryRead32(frame, parent) || parent <= frame ||
                parent > UINT32_MAX - 4 || !Memory::TryRead32(parent + 4, parentReturn)) break;
            std::fprintf(stderr, "[psp] failed allocation parent lr=%08x\n", parentReturn);
            frame = parent;
        }
    }
    if (heap == 0x9011299cu && (!ctx->gpr[3] || bytes >= 512 * 1024)) {
        std::fprintf(stderr, "[psp mem2] caller=%08x bytes=%u result=%08x\n",
                     caller, bytes, ctx->gpr[3]);
        if (bytes >= 3 * 1024 * 1024) {
            uint32_t frame = ctx->gpr[1];
            for (unsigned level = 0; level < 5 && Memory::Contains(frame, 8); ++level) {
                const uint32_t parent = Memory::Read32(frame);
                if (parent <= frame || !Memory::Contains(parent, 8)) break;
                std::fprintf(stderr, "[psp mem2] parent lr=%08x\n", Memory::Read32(parent + 4));
                frame = parent;
            }
        }
    }
#endif
}

extern "C" void func_8000B5C8(CpuContext* ctx)
{
    // Save-banner initialization expects a valid texture after this load.
    constexpr uint32_t saveBannerReadReturn = 0x8052c038u;
    if (ctx->lr == saveBannerReadReturn) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[4] = heap;
    }
    PspOriginalRipFromDisc(ctx);
}

extern "C" void func_802226D8(CpuContext* ctx)
{
#if defined(MKW_PSP_BOOT_TRACE)
    const uint32_t caller = ctx->lr;
    const uint32_t heap = ctx->gpr[5];
    const uint32_t pathAddress = ctx->gpr[3];
    char path[128]{};
    if (pathAddress) {
        for (size_t i = 0; i + 1 < sizeof(path); ++i) {
            path[i] = static_cast<char>(Memory::Read8(pathAddress + i));
            if (!path[i]) break;
        }
    }
#endif
    PspOriginalDvdRipper(ctx);
#if defined(MKW_PSP_BOOT_TRACE)
    std::fprintf(stderr, "[psp rip] caller=%08x heap=%08x result=%08x path=%s\n",
                 caller, heap, ctx->gpr[3], path);
#endif
}

extern "C" void func_80518E10(CpuContext* ctx)
{
    const uint32_t pathAddress = ctx->gpr[4];
    if (pathAddress && ctx->gpr[6] && Memory::Contains(pathAddress, 64)) {
        const auto* path = reinterpret_cast<const char*>(Memory::GetPointer(pathAddress, 64));
        const auto* end = static_cast<const char*>(std::memchr(path, 0, 64));
        const std::string_view archive = end ? std::string_view(path, end - path) : std::string_view{};
        const bool race = archive.starts_with("Race/") || archive.starts_with("/Race/") ||
                          archive == "/Scene/UI/Race.szs" ||
                          archive.starts_with("/Scene/UI/Race_");
        if (race && !g_raceResourcesLoading) {
            PspShowLoadingMessage("Loading race...");
            PspGx::ClearDecodedTextureCache();
            // Keep the 32-bank menu working set for navigation, then bound
            // retained code after it is no longer needed for the race.
            size_t racePreferredSlots = 24;
            size_t raceSlotLimit = 24;
#if defined(MKW_PSP_BOOT_TRACE)
            if (auto* marker = std::fopen("qa-race-bank20", "rb")) {
                std::fclose(marker);
                racePreferredSlots = 20;
            }
            if (auto* marker = std::fopen("qa-race-cache-full32", "rb")) {
                std::fclose(marker);
                raceSlotLimit = racePreferredSlots = 32;
            }
#endif
            PspCode::PspSetCodeBankSlotLimit(raceSlotLimit);
            PspCode::PspSetPreferredCodeBankSlots(racePreferredSlots);
            size_t releasedCodeBytes = 0;
            const size_t releasedCodeBanks = PspCode::PspReleaseIdleCodeBanks(&releasedCodeBytes);
            g_raceResourcesLoading = true;
#if defined(MKW_PSP_QA_PERF)
            StartRaceTrace();
            PspCode::StartRaceBankProfile();
#endif
#if defined(MKW_PSP_BOOT_TRACE)
        std::fprintf(stderr,
                         "[psp memory] race transition cache_limit=%zu preferred_slots=%zu released menu texture cache and %zu idle code banks (%zu bytes)\n",
                         raceSlotLimit, racePreferredSlots, releasedCodeBanks, releasedCodeBytes);
#endif
        }
        if (archive == "Race/Course/beginner_course.szs" || archive == "/Race/Course/beginner_course.szs")
            PspShowLoadingMessage("Loading Luigi Circuit...");
        if (IsPspSceneArchive(archive)) {
            char localPath[80];
            std::snprintf(localPath, sizeof(localPath), "DATA-PSP/files%s%s",
                          archive.starts_with('/') ? "" : "/", path);
            if (auto* file = std::fopen(localPath, "rb")) {
                std::array<uint8_t, 4> header{};
                const size_t read = std::fread(header.data(), 1, header.size(), file);
                const long archiveSize = std::fseek(file, 0, SEEK_END) == 0 ? std::ftell(file) : -1;
                std::fclose(file);
                if (read == header.size() && BigEndian::Read32(header.data()) == 0x55aa382du) {
                    // Load the pre-expanded U8 directly into the final guest heap.
                    ctx->gpr[6] = 0;
                    if (race && archiveSize > 0 && ctx->gpr[5]) {
                        CpuContext query = *ctx;
                        CpuContextScope scope(&query);
                        func_8051BED0(&query);
                        const uint32_t scene = query.gpr[3];
                        std::array<uint32_t, 5> heaps{ctx->gpr[5]};
                        if (scene) {
                            for (size_t i = 1; i < heaps.size(); ++i) {
                                heaps[i] = Memory::Read32(scene + 0xc7c + i * 4);
                            }
                        }
                        uint32_t bestSize = UINT32_MAX;
                        const bool baseHud = archive == "/Scene/UI/Race.szs";
                        const bool commonLanguage = archive.starts_with("/Race/Common_");
                        for (size_t i = 0; i < heaps.size(); ++i) {
                            const uint32_t heap = heaps[i];
                            if (!heap || (Memory::Read16(heap + 0x1c) & 1)) continue;
                            if (std::find(heaps.begin(), heaps.begin() + i, heap) != heaps.begin() + i)
                                continue;
                            query.gpr[3] = heap;
                            query.gpr[4] = 32;
                            func_80226C90(&query);
                            const uint32_t available = query.gpr[3];
#if defined(MKW_PSP_BOOT_TRACE)
                            std::fprintf(stderr, "[psp race] heap=%08x max=%u bytes=%ld path=%s\n",
                                         heap, available, archiveSize, path);
#endif
                            if (available >= static_cast<uint32_t>(archiveSize) + 256) {
                                if (commonLanguage && heap >= 0x90000000u && heap < 0xa0000000u) {
                                    ctx->gpr[5] = heap;
                                    break;
                                }
                                // Keep the base HUD in MEM1 when it fits, leaving
                                // MEM2 for the language archive and race buffers.
                                if (baseHud && heap >= 0x80000000u && heap < 0x81800000u) {
                                    ctx->gpr[5] = heap;
                                    break;
                                }
                                if (available >= bestSize) continue;
                                ctx->gpr[5] = heap;
                                bestSize = available;
                                // Keep the base HUD in MEM2 if both the language
                                // archive and the race working buffer will fit.
                                constexpr uint32_t hudMem2Headroom = 1152 * 1024;
                                if (heap == heaps[0] && !commonLanguage &&
                                    (!baseHud || available - archiveSize >= hudMem2Headroom)) break;
                            }
                        }
                    }
                    if (archive == "/Scene/UI/Font.szs") {
                        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) ctx->gpr[5] = heap;
                    } else if (archive == "/Scene/Model/Driver.szs" ||
                               (g_enterGrandPrix && (archive == "/Scene/Model/Earth.szs" ||
                                                    archive == "/Scene/Model/BackModel.szs" ||
                                                    archive == "/Scene/Model/MiiBody.szs"))) {
                        // Keep space for the single-player UI archive in MEM2
                        // by putting selected model archives in scene MEM1.
                        CpuContext query = *ctx;
                        CpuContextScope scope(&query);
                        func_8051BED0(&query);
                        const uint32_t scene = query.gpr[3];
                        if (scene && archiveSize > 0) {
                            // GameScene carves expandable subheaps out of
                            // both regions, leaving the parents near full.
                            for (const uint32_t offset : {0xc80u, 0xc84u, 0xc88u, 0xc8cu}) {
                                const uint32_t heap = Memory::Read32(scene + offset);
                                if (heap < 0x80000000u || heap >= 0x81800000u) continue;
                                query.gpr[3] = heap;
                                query.gpr[4] = 32;
                                func_80226C90(&query);
#if defined(MKW_PSP_BOOT_TRACE)
                                std::fprintf(stderr, "[psp archive] heap=%08x max=%u path=%s\n",
                                             heap, query.gpr[3], path);
#endif
                                if (query.gpr[3] >= static_cast<uint32_t>(archiveSize)) {
                                    ctx->gpr[5] = heap;
                                    break;
                                }
                            }
                        }
#if defined(MKW_PSP_BOOT_TRACE)
                        std::fprintf(stderr, "[psp archive] scene=%08x heap=%08x path=%s\n",
                                     scene, ctx->gpr[5], path);
#endif
                    }
                }
            }
        }
    }
    PspOriginalArchiveLoad(ctx);
}

extern "C" void func_8077F570(CpuContext* ctx)
{
    if (ctx->lr == 0x8055521cu && ctx->gpr[3] && g_sceneRuntimePool) {
        // Keep menu-renderer allocations out of the nearly full archive heaps.
        Memory::Write32(ctx->gpr[3] + 16, g_sceneRuntimePool);
    }
    PspOriginalMiiRenderInit(ctx);
}

extern "C" void func_8062C3A4(CpuContext* ctx)
{
    const uint32_t sectionId = ctx->gpr[4];
    g_grandPrixLayoutOverflow = 0;
    g_grandPrixLayoutOverflowSize = 0;
    const bool license = IsLicenseSection(sectionId);
    if (license || sectionId == 0x48) {
        g_raceResourcesLoading = false;
        g_raceMem1Heap = 0;
        g_raceMem2Heap = 0;
    }
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    std::fprintf(stderr, "[psp menu] create section=%02x direct_license=%d\n",
                 sectionId, license);
#endif
    if (license || sectionId == 0x45 || sectionId == 0x46 || sectionId == 0x48) {
        CpuContext call = *ctx;
        CpuContextScope scope(&call);
        BindPspPlayerOne(call);
    }
    if (!license && sectionId != 0x48) {
        PspOriginalCreateSectionPages(ctx);
        return;
    }
    const uint32_t section = ctx->gpr[3];
    CpuContext call = *ctx;
    CpuContextScope scope(&call);
    if (sectionId == 0x48) {
        func_8051BED0(&call);
        const uint32_t scene = call.gpr[3];
        const uint32_t mem2Heap = scene ? Memory::Read32(scene + 0xc98) : 0;
        if (mem2Heap && Memory::Contains(mem2Heap, 0x20)) {
            call.gpr[3] = mem2Heap;
            call.gpr[4] = 32;
            func_80226C90(&call);
            const uint32_t allocatable = call.gpr[3];
            constexpr uint32_t sceneHeadroom = 64 * 1024;
            if (allocatable >= 2 * sceneHeadroom) {
                const uint32_t budget = std::min(allocatable - sceneHeadroom,
                                                 kMaxGrandPrixLayoutOverflowSize);
                call.gpr[3] = budget;
                call.gpr[4] = mem2Heap;
                call.gpr[5] = 0;
                PspOriginalExpHeapCreate(&call);
                g_grandPrixLayoutOverflow = call.gpr[3];
                g_grandPrixLayoutOverflowSize = call.gpr[3] ? budget : 0;
            }
#if defined(MKW_PSP_BOOT_TRACE)
            std::fprintf(stderr, "[psp menu] layout overflow heap=%08x bytes=%u free_before=%u\n",
                         g_grandPrixLayoutOverflow, g_grandPrixLayoutOverflowSize, allocatable);
#endif
        }
        // Keep the original Grand Prix flow and model renderer. The full
        // single-player section also builds the ghost, VS, and battle pages.
        for (const uint32_t page : {0x4bu, 0x4du, 0x4fu, 0x51u, 0x52u, 0x53u, 0x5cu, 0x5eu,
                                    0x6au}) {
            call.gpr[3] = section;
            call.gpr[4] = page;
            func_80622D08(&call);
        }
        return;
    }
    // Keep the system notifications and overlay, then create the stock license page.
    for (const uint32_t page : {0x4du, 0x52u, 0x54u, 0x55u, 0x56u, 0x5eu, 0x65u}) {
        call.gpr[3] = section;
        call.gpr[4] = page;
        func_80622D08(&call);
    }
}

PPC_NATIVE_OVERRIDE_VOID(8062C3A4, func_8062C3A4, (CpuContext* ctx), (ctx));

extern "C" void func_80630094(CpuContext* ctx)
{
#if defined(MKW_PSP_BOOT_TRACE)
    std::fprintf(stderr, "[psp menu] layer section=%02x direct_license=%d\n",
                 ctx->gpr[4], IsLicenseSection(ctx->gpr[4]));
#endif
    if (ctx->gpr[4] == 0x48) {
        const uint32_t section = ctx->gpr[3];
        CpuContext call = *ctx;
        CpuContextScope scope(&call);
        // PAL SinglePlayer::OnButtonClick initializes these fields for
        // button zero (Grand Prix). The mode picker itself is omitted.
        const uint32_t manager = Memory::Read32(0x809c1e38u);
        const uint32_t menuData = Memory::Read32(manager + 0x98);
        const uint32_t raceData = Memory::Read32(0x809bd728u);
        Memory::Write32(menuData + 0x74, 2);
        Memory::Write32(raceData + 0x1780, Memory::Read32(raceData + 0x1780) & ~3u);
        Memory::Write32(raceData + 0x1770, 0);
        for (uint32_t player = 0; player < 12; ++player)
            Memory::Write32(raceData + 0xc28 + player * 0xf0, player != 0);
        Memory::Write32(raceData + 0x1760, 0);
        Memory::Write32(raceData + 0x1764, 5);
        call.gpr[3] = section;
        call.gpr[4] = 0x5e;
        func_80622DA0(&call);
        call.gpr[3] = section;
        call.gpr[4] = 0x6a;
        func_80622DA0(&call);
        return;
    }
    if (!IsLicenseSection(ctx->gpr[4])) {
        PspOriginalAddInitialLayers(ctx);
        return;
    }
    const uint32_t section = ctx->gpr[3];
    CpuContext call = *ctx;
    CpuContextScope scope(&call);
    for (const uint32_t page : {0x54u, 0x5eu, 0x65u}) {
        call.gpr[3] = section;
        call.gpr[4] = page;
        func_80622DA0(&call);
    }
}

PPC_NATIVE_OVERRIDE_VOID(80630094, func_80630094, (CpuContext* ctx), (ctx));

extern "C" void func_8083FBB8(CpuContext* ctx)
{
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (!section || Memory::Read32(section) != 0x48) {
        PspOriginalGrandPrixClassBack(ctx);
        return;
    }
    ctx->gpr[4] = 0x41;
    ctx->gpr[5] = 0;
    ctx->fpr[1].d = 0;
    func_806024B0(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(8083FBB8, func_8083FBB8, (CpuContext* ctx), (ctx));

static void InitDeferredGrandPrixPage(CpuContext* ctx)
{
    const uint32_t page = ctx->gpr[4];
    if (page < 0x6b || page > 0x6f) return;
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (!section || Memory::Read32(section) != 0x48 ||
        Memory::Read32(section + 8 + page * 4)) return;
    static constexpr const char* messages[] = {
        "Loading drivers...", "Loading vehicles...", "Loading drift options...",
        "Loading cups...", "Loading course selection..."
    };
    PspShowLoadingMessage(messages[page - 0x6b]);
    CpuContext call = *ctx;
    CpuContextScope scope(&call);
    func_8051BED0(&call);
    const uint32_t scene = call.gpr[3];
    const uint32_t sceneHeap = scene ? Memory::Read32(scene + 0xc94) : 0;
    const uint32_t sceneMem2 = scene ? Memory::Read32(scene + 0xc98) : 0;
    const uint16_t heapFlags = sceneHeap ? Memory::Read16(sceneHeap + 0x1c) : 0;
    const uint16_t mem2Flags = sceneMem2 ? Memory::Read16(sceneMem2 + 0x1c) : 0;
    // After startup the Wii closes these heaps to allocations.
    // Reopen them only while constructing the deferred page.
    if (sceneHeap) Memory::Write16(sceneHeap + 0x1c, heapFlags & ~1u);
    if (sceneMem2) Memory::Write16(sceneMem2 + 0x1c, mem2Flags & ~1u);
    if (sceneHeap) {
        call.gpr[3] = sceneHeap;
        func_80229D74(&call);
    }
    const uint32_t previousHeap = sceneHeap ? call.gpr[3] : 0;
    constexpr uint32_t modelRenderer = 0x7f;
    if ((page == 0x6b || page == 0x6c) &&
        !Memory::Read32(section + 8 + modelRenderer * 4)) {
        call.gpr[3] = section;
        call.gpr[4] = modelRenderer;
        func_80622D08(&call);
    }
    call.gpr[3] = section;
    call.gpr[4] = page;
    func_80622D08(&call);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    std::fprintf(stderr, "[psp menu] deferred page=%02x object=%08x\n", page,
                 Memory::Read32(section + 8 + page * 4));
#endif
    if (sceneHeap) {
        call.gpr[3] = previousHeap;
        func_80229D74(&call);
    }
    if (sceneHeap) Memory::Write16(sceneHeap + 0x1c, heapFlags);
    if (sceneMem2) Memory::Write16(sceneMem2 + 0x1c, mem2Flags);
}

extern "C" void func_80837720(CpuContext* ctx)
{
    InitDeferredGrandPrixPage(ctx);
    PspOriginalLoadNextMenuPage(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80837720, func_80837720, (CpuContext* ctx), (ctx));

extern "C" void func_8083761C(CpuContext* ctx)
{
    const uint32_t page = ctx->gpr[4];
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (page >= 0x6b && page <= 0x6f && section &&
        Memory::Read32(section) == 0x48 && !Memory::Read32(section + 8 + page * 4)) {
        g_deferredSection = section;
        g_deferredPage = page;
        g_deferredPreviousPage = Memory::Read32(ctx->gpr[3] + 4);
    }
    PspOriginalLoadNextMenuPageWithDelay(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(8083761C, func_8083761C, (CpuContext* ctx), (ctx));

extern "C" void func_806224F8(CpuContext* ctx)
{
#if defined(MKW_PSP_QA_PERF)
    PSP_TIME_SCOPE(sectionUpdate);
#endif
    if (g_deferredSection) {
        const uint32_t section = std::exchange(g_deferredSection, 0u);
        if (section == ctx->gpr[3]) {
            CpuContext call = *ctx;
            CpuContextScope scope(&call);
            const uint32_t page = g_deferredPage;
            call.gpr[4] = page;
            InitDeferredGrandPrixPage(&call);
            const uint32_t object = Memory::Read32(section + 8 + page * 4);
            if (object) Memory::Write32(object + 0x3ec, g_deferredPreviousPage);
        }
    }
    PspOriginalSectionUpdate(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(806224F8, func_806224F8, (CpuContext* ctx), (ctx));

extern "C" void func_805F5230(CpuContext* ctx)
{
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (!section || Memory::Read32(section) != 0x48) {
        PspOriginalModelRendererInit(ctx);
        return;
    }

    // A missing MenuModelMgr selects the stock no-preview initialization,
    // while retaining the ModelRenderer page used by the selection controls.
    constexpr uint32_t modelManagerSlot = 0x809c1988u;
    const uint32_t modelManager = Memory::Read32(modelManagerSlot);
    Memory::Write32(modelManagerSlot, 0);
    PspOriginalModelRendererInit(ctx);
    Memory::Write32(modelManagerSlot, modelManager);
}
PPC_NATIVE_OVERRIDE_VOID(805F5230, func_805F5230, (CpuContext* ctx), (ctx));

extern "C" void func_805EB7A0(CpuContext* ctx)
{
    const uint32_t page = ctx->gpr[3];
    const uint32_t button = ctx->gpr[4];
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    std::fprintf(stderr, "[psp menu] license pressed button=%u hud=%u\n",
                 button ? Memory::Read32(button + 576) : UINT32_MAX, ctx->gpr[5]);
#endif
    if (!button || Memory::Read32(button + 576) != 1) return;
    const uint32_t saveManager = Memory::Read32(0x809bd748u);
    const uint32_t licenses = saveManager ? Memory::Read32(saveManager + 20) : 0;
    const bool createLicense = licenses && Memory::Read32(licenses + 8) != 0x524b5044u;
    PspOriginalLicenseClick(ctx);
    constexpr uint32_t nextPageOffset = 4872;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    std::fprintf(stderr, "[psp menu] license next page=%02x\n", Memory::Read32(page + nextPageOffset));
#endif
    const auto nextPage = Memory::Read32(page + nextPageOffset);
    const bool enterGrandPrix = nextPage == 0x5a;
    if ((createLicense && nextPage == 0x52) || enterGrandPrix) {
        // The original handler selected the license. Use the page's normal
        // scene transition for the stock Mii picker or single-player menu.
        const uint32_t section = enterGrandPrix ? 0x48 : 0x45;
        Memory::Write32(page + nextPageOffset, UINT32_MAX);
        g_enterGrandPrix = enterGrandPrix;
        if (enterGrandPrix) PspShowLoadingMessage("Loading Grand Prix...");
        ctx->gpr[3] = page;
        ctx->gpr[4] = section;
        ctx->gpr[5] = 0;
        ctx->fpr[1].d = 0;
#if defined(MKW_PSP_BOOT_TRACE)
        std::fprintf(stderr, "[psp menu] license requested section=%02x\n", section);
#endif
        func_806024B0(ctx);
#if defined(MKW_PSP_BOOT_TRACE)
        const uint32_t sectionManager = Memory::Read32(0x809c1e38u);
        std::fprintf(stderr, "[psp menu] transition pending=%02x delay=%u phase=%u\n",
                     Memory::Read32(sectionManager + 12), Memory::Read32(sectionManager + 28),
                     Memory::Read32(sectionManager + 48));
#endif
    }
}
PPC_NATIVE_OVERRIDE_VOID(805EB7A0, func_805EB7A0, (CpuContext* ctx), (ctx));

extern "C" void func_805EABB8(CpuContext* ctx)
{
    const uint32_t page = ctx->gpr[3];
    PspOriginalLicenseInit(ctx);

    CpuContext call = *ctx;
    CpuContextScope scope(&call);
    for (uint32_t slot = 1; slot < 4; ++slot) {
        const uint32_t button = page + 0x468 + slot * 0x254;
        Memory::Write8(button + 0x80, 1); // LayoutUIControl's hidden flag.
        call.gpr[3] = button;
        call.gpr[4] = 0;
        func_805BDBD4(&call); // Remove the hidden button from player navigation.
    }
}
PPC_NATIVE_OVERRIDE_VOID(805EABB8, func_805EABB8, (CpuContext* ctx), (ctx));

extern "C" void func_80848568(CpuContext* ctx)
{
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (section && Memory::Read32(section) == 0x45) {
        CpuContext call = *ctx;
        CpuContextScope scope(&call);
        // The section switch can clear the controller after page creation.
        // Restore the binding before the picker initializes its input holders.
        BindPspPlayerOne(call);
    }
    PspOriginalMiiSelectActivate(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80848568, func_80848568, (CpuContext* ctx), (ctx));

extern "C" void func_808487EC(CpuContext* ctx)
{
    const uint32_t page = ctx->gpr[3];
    const uint32_t button = ctx->gpr[4];
    const uint32_t buttonId = button ? Memory::Read32(button + 0x240) : UINT32_MAX;
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
#if defined(MKW_PSP_BOOT_TRACE)
    std::fprintf(stderr, "[psp menu] Mii clicked button=%u hud=%u\n",
                 buttonId, ctx->gpr[5]);
#endif
    PspOriginalMiiSelectClick(ctx);
    if (!section || Memory::Read32(section) != 0x45 || buttonId >= 10) return;
    const uint32_t licenseChangePage = Memory::Read32(section + 0x1a0);
    if (!licenseChangePage) return;
    const uint32_t saveManager = Memory::Read32(0x809bd748u);
    const uint32_t licenses = saveManager ? Memory::Read32(saveManager + 20) : 0;
    if (!licenses || Memory::Read32(licenses + 8) == 0x524b5044u) return;

    // The stock click copied the Mii into LicenseChangeMii. Use its normal
    // save routine, then proceed directly to single-player as on later boots.
    ctx->gpr[3] = licenseChangePage;
    func_805ECF2C(ctx);
    if (Memory::Read32(licenses + 8) != 0x524b5044u) return;
    // Cancel the queued confirmation page before starting the scene exit.
    Memory::Write32(page + 0x3e8, UINT32_MAX);
    g_enterGrandPrix = true;
    ctx->gpr[3] = page;
    ctx->gpr[4] = 0x48;
    ctx->gpr[5] = 0;
    ctx->fpr[1].d = 0;
    func_806024B0(ctx);
#if defined(MKW_PSP_BOOT_TRACE)
    std::fprintf(stderr, "[psp menu] created first license, pending section=%02x\n",
                 Memory::Read32(manager + 12));
#endif
}
PPC_NATIVE_OVERRIDE_VOID(808487EC, func_808487EC, (CpuContext* ctx), (ctx));

extern "C" void PspOriginalTplPaletteInit(CpuContext* ctx);
extern "C" void func_801B7410(CpuContext* ctx)
{
#if defined(MKW_PSP_QA_PERF)
    const uint32_t palette = ctx->gpr[3];
    uint32_t header[4]{};
    const bool headerMapped = palette >= 0x80000000u && Memory::Contains(palette, sizeof(header));
    if (headerMapped) {
        for (uint32_t i = 0; i < 4; ++i)
            header[i] = Memory::Read32(palette + 4 * i);
    }
    if (!headerMapped || header[0] != 0x0020af30u) {
        uint32_t parent = 0, returnAddress = 0;
        if (Memory::TryRead32(ctx->gpr[1], parent) && parent > ctx->gpr[1] && parent <= UINT32_MAX - 4)
            Memory::TryRead32(parent + 4, returnAddress);
        char line[180];
        std::snprintf(line, sizeof(line),
                      "[psp tpl invalid] lr=%08x parent=%08x palette=%08x mapped=%d words=%08x,%08x,%08x,%08x\n",
                      ctx->lr, returnAddress, palette, headerMapped, header[0], header[1], header[2], header[3]);
        std::fputs(line, stderr);
    }
#endif
#if defined(MKW_PSP_BOOT_TRACE)
    static unsigned logged = 0;
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    if (section && Memory::Read32(section) == 0x3f && logged++ < 128) {
        const uint32_t address = ctx->gpr[4];
        std::fprintf(stderr, "[psp tpl init] pc=%08x lr=%08x r3=%08x r4=%08x r5=%08x",
                     ctx->pc, ctx->lr, ctx->gpr[3], address, ctx->gpr[5]);
        if (Memory::Contains(address, 16))
            std::fprintf(stderr, " data=%08x %08x %08x %08x",
                         Memory::Read32(address), Memory::Read32(address + 4),
                         Memory::Read32(address + 8), Memory::Read32(address + 12));
        std::fprintf(stderr, "\n");
    }
#endif
    PspOriginalTplPaletteInit(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(801B7410, func_801B7410, (CpuContext* ctx), (ctx));

#if defined(MKW_PSP_BOOT_TRACE)
namespace {
uint32_t MutableTitleTplBytes(uint32_t address)
{
    if (!Memory::Contains(address, 64) || Memory::Read32(address) != 0x0020af30u ||
        Memory::Read32(address + 4) != 1) return 0;
    const uint32_t descriptor = Memory::Read32(address + 8);
    if (descriptor > 0x100 || !Memory::Contains(address + descriptor, 8)) return 0;
    const uint32_t texture = Memory::Read32(address + descriptor);
    const uint32_t palette = Memory::Read32(address + descriptor + 4);
    if (palette || texture > 0x100 || !Memory::Contains(address + texture, 36)) return 0;
    const uint32_t height = Memory::Read16(address + texture);
    const uint32_t width = Memory::Read16(address + texture + 2);
    const uint32_t format = Memory::Read32(address + texture + 4);
    const uint32_t data = Memory::Read32(address + texture + 8);
    if (!width || !height || (format != 3 && format != 4 && format != 5)) return 0;
    const uint32_t imageBytes = ((width + 3) / 4) * ((height + 3) / 4) * 32;
    if (data > UINT32_MAX - imageBytes) return 0;
    const uint32_t bytes = data + imageBytes;
    return bytes <= 1024 * 1024 && Memory::Contains(address, bytes) ? bytes : 0;
}
}

extern "C" void func_800841B0(CpuContext* ctx)
{
    const uint32_t type = ctx->gpr[4];
    const uint32_t caller = ctx->lr;
    const uint32_t name = ctx->gpr[5];
    static unsigned resourceLogged = 0;
    static unsigned layoutLogged = 0;
    const uint32_t manager = Memory::Read32(0x809c1e38u);
    const uint32_t section = manager ? Memory::Read32(manager) : 0;
    const uint32_t sectionId = section ? Memory::Read32(section) : UINT32_MAX;
    const char* path = Memory::Contains(name, 48)
        ? reinterpret_cast<const char*>(Memory::GetPointer(name, 48)) : "";
    const bool traceResource = resourceLogged < 180 ||
        (sectionId == 0x3f && type == 0x74696d67u);
    if (traceResource) {
        ++resourceLogged;
        std::fprintf(stderr, "[psp resource] section=%02x caller=%08x type=%08x name=%.48s\n",
                     sectionId, caller, type, path);
    }
    if (g_enterGrandPrix && layoutLogged < 32) {
        ++layoutLogged;
        const uint32_t head = ctx->gpr[3] + 8;
        std::fprintf(stderr, "[psp layout] lr=%08x list=%08x first=%08x type=%08x name=%.48s\n",
                     ctx->lr, head, Memory::Read32(head), ctx->gpr[4], path);
    }
    PspOriginalLayoutResourceLookup(ctx);
    if (ctx->gpr[3] && std::strncmp(path, "tt_title_", 9) == 0 &&
        g_sceneRuntimePool) {
        const uint32_t source = ctx->gpr[3];
        const uint32_t bytes = MutableTitleTplBytes(source);
        if (bytes) {
            CpuContext allocation = *ctx;
            allocation.gpr[3] = bytes;
            allocation.gpr[4] = 32;
            allocation.gpr[5] = g_sceneRuntimePool;
            func_80229814(&allocation);
            const uint32_t copy = allocation.gpr[3];
            if (copy && Memory::Contains(copy, bytes)) {
                std::memcpy(Memory::GetPointer(copy, bytes), Memory::GetPointer(source, bytes), bytes);
                ctx->gpr[3] = copy;
#if defined(MKW_PSP_BOOT_TRACE)
                std::fprintf(stderr, "[psp tpl copy] source=%08x copy=%08x bytes=%u name=%.48s\n",
                             source, copy, bytes, path);
#endif
            } else {
#if defined(MKW_PSP_BOOT_TRACE)
                std::fprintf(stderr, "[psp tpl copy] allocation failed bytes=%u name=%.48s\n",
                             bytes, path);
#endif
            }
        }
    }
    if (traceResource) {
        std::fprintf(stderr, "[psp resource] result=%08x caller=%08x name=%.48s\n",
                     ctx->gpr[3], caller, path);
        if (ctx->gpr[3] && std::strncmp(path, "tt_title_", 9) == 0 &&
            Memory::Contains(ctx->gpr[3], 16)) {
            std::fprintf(stderr, "[psp tpl bytes] %08x %08x %08x %08x name=%.48s\n",
                         Memory::Read32(ctx->gpr[3]), Memory::Read32(ctx->gpr[3] + 4),
                         Memory::Read32(ctx->gpr[3] + 8), Memory::Read32(ctx->gpr[3] + 12), path);
        }
    }
    if (g_enterGrandPrix && !ctx->gpr[3] && Memory::Contains(name, 48)) {
        std::fprintf(stderr, "[psp layout] missing resource caller=%08x type=%08x name=%.48s\n", caller, type,
                     reinterpret_cast<const char*>(Memory::GetPointer(name, 48)));
    }
}
PPC_NATIVE_OVERRIDE_VOID(800841B0, func_800841B0, (CpuContext* ctx), (ctx));

extern "C" void func_8007A170(CpuContext* ctx)
{
    const uint32_t layout = ctx->gpr[3];
    const uint32_t resource = ctx->gpr[4];
    PspOriginalLayoutBuild(ctx);
    const uint32_t rootPane = Memory::Read32(layout + 0x10);
    if (g_enterGrandPrix && (!ctx->gpr[3] || !rootPane)) {
        std::fprintf(stderr, "[psp layout] build result=%u layout=%08x resource=%08x root=%08x\n",
                     ctx->gpr[3], layout, resource, rootPane);
    }
}
PPC_NATIVE_OVERRIDE_VOID(8007A170, func_8007A170, (CpuContext* ctx), (ctx));
#elif defined(MKW_PSP_QA_PERF)
extern "C" void func_800841B0(CpuContext* ctx)
{
    static const bool profileResources = [] {
        auto* file = std::fopen("qa-profile-resources", "rb");
        if (file) std::fclose(file);
        return file != nullptr;
    }();
    if (!profileResources) {
        PspOriginalLayoutResourceLookup(ctx);
        return;
    }

    static unsigned calls = 0, samples = 0, misses = 0, windowCalls = 0;
    static uint64_t sampleMicros = 0, maxSampleMicros = 0;
    const bool sample = (calls & 15u) == 0;
    const uint64_t start = sample ? sceKernelGetSystemTimeWide() : 0;
    PspOriginalLayoutResourceLookup(ctx);
    ++calls;
    misses += ctx->gpr[3] == 0;
    ++windowCalls;
    if (sample) {
        const uint64_t elapsed = sceKernelGetSystemTimeWide() - start;
        sampleMicros += elapsed;
        if (elapsed > maxSampleMicros) maxSampleMicros = elapsed;
        ++samples;
    }
    if (windowCalls == 4096) {
        char line[144];
        std::snprintf(line, sizeof(line),
                      "[psp resource profile] calls=%u samples=%u misses=%u avg_us=%llu max_us=%llu\n",
                      calls, samples, misses,
                      static_cast<unsigned long long>(samples ? sampleMicros / samples : 0),
                      static_cast<unsigned long long>(maxSampleMicros));
        std::fputs(line, stderr);
        windowCalls = samples = misses = 0;
        sampleMicros = maxSampleMicros = 0;
    }
}
PPC_NATIVE_OVERRIDE_VOID(800841B0, func_800841B0, (CpuContext* ctx), (ctx));
#endif

extern "C" void PspSkipDpdPointer(CpuContext*)
{
    // PSP menu navigation uses buttons and the analog stick.
}
PPC_NATIVE_OVERRIDE_VOID(805C960C, PspSkipDpdPointer, (CpuContext* ctx), (ctx));
PPC_NATIVE_OVERRIDE_VOID(805C96A4, PspSkipDpdPointer, (CpuContext* ctx), (ctx));

extern "C" void func_807459E4(CpuContext* ctx)
{
    // WiiController::Init still constructs its bookkeeping even though the
    // PSP exposes a wired GameCube pad. Leave the unused motion path idle.
    if (ctx->lr != 0x8051f2ecu) PspOriginalMotionInit(ctx);
}

extern "C" void func_80672CC8(CpuContext* ctx)
{
    // Fresh-save setup creates WiiConnect24's VFF files after allocating
    // rksys.dat. Offline PSP sessions have no WC24 service or VFF storage.
    if (ctx->lr == 0x8052cac8u) {
        ctx->gpr[3] = 0;
        return;
    }
    PspOriginalWiiConnect24SaveInit(ctx);
}


extern "C" uint32_t PspLoadSilentSoundGroup(uint32_t, uint32_t, uint32_t, uint32_t)
{
    // Audio output is deferred. Keep the Wii archive and AI/DSP timing live
    // while omitting the sound-group sample data from the Wii heap.
    return 1;
}

extern "C" void func_802114F0(CpuContext* ctx)
{
    const uint32_t args = ctx->gpr[4];
    // PAL passes a 6 MiB sound heap. The PSP opens the archive and keeps its
    // metadata but omits group samples, so it can use a smaller root heap.
    if (args && Memory::Read32(args + 28) == 6 * 1024 * 1024) {
        if (const uint32_t heap = RootMem1Heap(ctx->gpr[13])) {
            // Reserve before scene creation partitions the remaining space.
            // GameScene destroys its own child on exit, allowing reuse here.
            if (!g_sceneRuntimePool) {
                CpuContext reserve = *ctx;
                reserve.gpr[3] = kSceneRuntimePoolSize;
                reserve.gpr[4] = heap;
                reserve.gpr[5] = 0;
                PspOriginalExpHeapCreate(&reserve);
                g_sceneRuntimePool = reserve.gpr[3];
            }
            Memory::Write32(args, heap);
            Memory::Write32(args + 28, 1536 * 1024);
#if defined(MKW_PSP_BOOT_TRACE)
            std::fprintf(stderr, "[psp audio] archive heap=%08x scene pool=%08x\n",
                         heap, g_sceneRuntimePool);
#endif
        }
    }
    PspOriginalExpAudioInit(ctx);
}

extern "C" void func_8021318C(CpuContext* ctx)
{
    if (ctx->lr == 0x806fe028u) {
        ctx->gpr[5] = kSilentSceneSoundHeapSize;
    }
    PspOriginalSoundHeapInit(ctx);
}
PPC_NATIVE_OVERRIDE(800A28B0, PspLoadSilentSoundGroup, uint32_t,
                    (uint32_t player, uint32_t group, uint32_t heap, uint32_t blockSize),
                    (player, group, heap, blockSize));
extern "C" void func_800A28B0(CpuContext* ctx)
{
    ctx->gpr[3] = PspLoadSilentSoundGroup(ctx->gpr[3], ctx->gpr[4], ctx->gpr[5], ctx->gpr[6]);
}

extern "C" void PspCreateSilentHomeMenuSound(uint32_t, uint32_t, uint32_t)
{
    // The Wii HOME Menu's sound is deferred with all other PSP audio output.
}
PPC_NATIVE_OVERRIDE_VOID(80177740, PspCreateSilentHomeMenuSound,
                         (uint32_t archive, uint32_t buffer, uint32_t size), (archive, buffer, size));
extern "C" void func_80177740(CpuContext* ctx)
{
    PspCreateSilentHomeMenuSound(ctx->gpr[3], ctx->gpr[4], ctx->gpr[5]);
}

extern "C" int32_t PspDwcInitOffline(uint32_t, uint32_t)
{
    // The PSP runtime has no IOS network devices for Nintendo WFC.
    return -1;
}
PPC_NATIVE_OVERRIDE(800CCC80, PspDwcInitOffline, int32_t,
                    (uint32_t alloc, uint32_t free), (alloc, free));

extern "C" void func_800CCC80(CpuContext* ctx)
{
    ctx->gpr[3] = static_cast<uint32_t>(PspDwcInitOffline(ctx->gpr[3], ctx->gpr[4]));
}
#endif

namespace {
constexpr uint32_t relBase = 0x805102e0u;
constexpr uint32_t relLength = 4934832u;
using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

File Open(const char* path)
{
    File file(std::fopen(path, "rb"), std::fclose);
    if (!file) throw std::runtime_error(std::string("Missing file: ") + path);
    return file;
}

long Length(FILE* file)
{
    if (std::fseek(file, 0, SEEK_END) != 0) throw std::runtime_error("Cannot seek game file");
    const long length = std::ftell(file);
    if (length < 0) throw std::runtime_error("Cannot measure game file");
    return length;
}

void Read(FILE* file, uint32_t offset, void* target, size_t bytes)
{
    if (std::fseek(file, offset, SEEK_SET) != 0 ||
        std::fread(target, 1, bytes, file) != bytes)
        throw std::runtime_error("Short read from game file");
}

#if defined(MKW_PSP_BANKED)
struct ResidentBankMap {
    struct Entry { uint32_t linked, resident; };
    struct ResolveCacheEntry { uint32_t linked = UINT32_MAX, resident = 0; };
    std::vector<Entry> entries;
    uint32_t base, gpDelta;
    mutable std::array<ResolveCacheEntry, 1024> resolveCache{};

    ResidentBankMap()
    {
        auto file = Open("StaticR.map");
        const auto length = Length(file.get());
        uint32_t header[5];
        Read(file.get(), 0, header, sizeof(header));
        if (std::memcmp(header, "MKWM", 4) != 0 || header[1] != 2 ||
            header[2] == 0 || header[2] > 65536 ||
            uint64_t(length) != sizeof(header) + uint64_t(header[2]) * sizeof(Entry))
            throw std::runtime_error("Invalid PSP code bank map");
        const auto text = reinterpret_cast<uintptr_t>(_ftext);
        if (header[4] >= text)
            throw std::runtime_error("Invalid PSP module text offset");
        base = text - header[4];
        gpDelta = base + header[3];
        entries.resize(header[2]);
        Read(file.get(), sizeof(header), entries.data(), entries.size() * sizeof(Entry));
        for (size_t i = 0; i < entries.size(); ++i) {
            if ((i && entries[i - 1].linked >= entries[i].linked) ||
                uint64_t(base) + entries[i].resident > UINT32_MAX)
                throw std::runtime_error("Invalid PSP code bank address");
        }
    }

    static uint32_t Resolve(uint32_t address, void* context)
    {
        const auto& map = *static_cast<ResidentBankMap*>(context);
        const uint32_t slot = (address * 2654435761u) >> 22;
        auto& cached = map.resolveCache[slot];
#if defined(MKW_PSP_QA_PERF)
        ++PspMenuTiming::resolveCalls;
#endif
        if (cached.linked == address) {
#if defined(MKW_PSP_QA_PERF)
            ++PspMenuTiming::resolveCacheHits;
#endif
            return cached.resident;
        }
        const auto it = std::lower_bound(map.entries.begin(), map.entries.end(), address,
            [](const Entry& entry, uint32_t target) { return entry.linked < target; });
        const uint32_t result = it == map.entries.end() || it->linked != address
            ? 0 : map.base + it->resident;
        cached = {address, result};
        return result;
    }
};
#endif

void RecordBootProgress(const char* line, const char* mode = "a")
{
    if (auto* file = std::fopen("wiicompiled-boot.log", mode)) {
        std::fputs(line, file);
        std::fputc('\n', file);
        std::fclose(file);
    }
}

#if defined(MKW_PSP_BOOT_SAMPLER) || defined(MKW_PSP_QA_PERF)
void RecordBootHeap(const char* phase)
{
    static const bool enabled = [] {
        auto* file = std::fopen("qa-boot-heap", "rb");
        if (!file) return false;
        std::fclose(file);
        return true;
    }();
    if (!enabled) return;
    const auto heap = mallinfo();
    char line[192];
    std::snprintf(line, sizeof(line),
                  "heap phase=%s arena=%d free=%d break=%p kernel_free=%d kernel_largest=%d",
                  phase, heap.arena, heap.fordblks, sbrk(0),
                  sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize());
    RecordBootProgress(line);
}
#endif

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_BOOT_SAMPLER)
struct BootTrace {
    const volatile CpuContext* cpu;
    const volatile uint32_t* translatedAddress;
    SceUID bootThread;
};

int TraceBoot(SceSize bytes, void* data)
{
    if (bytes != sizeof(BootTrace)) return 1;
    const auto trace = *static_cast<BootTrace*>(data);
    for (unsigned sample = 0; sample < 720; ++sample) {
        // Startup can exit before the old five-second heartbeat. Capture the
        // guest PC frequently while diagnosing the PSP boot path.
        sceKernelDelayThread(sample < 120 ? 100000 : 2000000);
        char line[448];
        const volatile int* frameCount = &g_gxFrameCount;
        uint32_t stack = trace.cpu->gpr[1];
        uint32_t returns[4]{};
        for (auto& returnAddress : returns) {
            uint32_t nextStack = 0;
            if (!Memory::TryRead32(stack, nextStack) || nextStack <= stack ||
                nextStack > UINT32_MAX - 4 ||
                !Memory::TryRead32(nextStack + 4, returnAddress))
                break;
            stack = nextStack;
        }
        uint32_t manager = 0, pending = 0, phase = 0, page = UINT32_MAX;
        if (Memory::TryRead32(0x809c1e38u, manager) && manager) {
            Memory::TryRead32(manager + 12, pending);
            Memory::TryRead32(manager + 48, phase);
            uint32_t section = 0, layerCount = 0, topLayer = 0;
            if (Memory::TryRead32(manager, section) && section &&
                Memory::TryRead32(section + 892, layerCount) && layerCount && layerCount <= 10 &&
                Memory::TryRead32(section + 852 + (layerCount - 1) * 4, topLayer) && topLayer)
                Memory::TryRead32(topLayer + 4, page);
        }
        const char* fiberStatus = "";
#ifdef MKW_PSP_BOOT_SAMPLER
        char fiberStage[32];
        std::snprintf(fiberStage, sizeof(fiberStage), " fiber_stage=%lu",
                      static_cast<unsigned long>(g_pspFiberSwitchPhase));
        fiberStatus = fiberStage;
#endif
        std::snprintf(line, sizeof(line),
                      "[psp trace] translated=%08lx pc=%08lx lr=%08lx sp=%08lx r3=%08lx frames=%d returns=%08lx,%08lx,%08lx,%08lx pending=%02x phase=%u page=%02x sample=%u time_us=%lu free=%d largest=%d stack_free=%d%s\n",
                      static_cast<unsigned long>(*trace.translatedAddress),
                      static_cast<unsigned long>(trace.cpu->pc),
                      static_cast<unsigned long>(trace.cpu->lr),
                      static_cast<unsigned long>(trace.cpu->gpr[1]),
                      static_cast<unsigned long>(trace.cpu->gpr[3]), *frameCount,
                      static_cast<unsigned long>(returns[0]),
                      static_cast<unsigned long>(returns[1]),
                      static_cast<unsigned long>(returns[2]),
                      static_cast<unsigned long>(returns[3]), pending, phase, page, sample,
                      static_cast<unsigned long>(sceKernelGetSystemTimeLow()),
                      sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize(),
                      sceKernelGetThreadStackFreeSize(trace.bootThread),
                      fiberStatus);
        std::fputs(line, stderr);
        std::fflush(stderr);
        RecordBootProgress(line);
    }
    return 0;
}
#endif

void LoadDol()
{
    auto file = Open("main.dol");
    const auto length = Length(file.get());
    if (length < 256 || length > 16 * 1024 * 1024)
        throw std::runtime_error("Invalid PAL DOL length");
    std::array<uint8_t, 256> header;
    Read(file.get(), 0, header.data(), header.size());
    const auto layout = PalDol::ParseHeader(header, static_cast<uint32_t>(length));
    if (layout.bssSize)
        std::memset(Memory::GetPointer(layout.bss, layout.bssSize), 0, layout.bssSize);
    for (const auto& section : layout.sections)
        Read(file.get(), section.offset, Memory::GetPointer(section.address, section.size), section.size);
    for (const auto& section : layout.sections)
        if (section.text)
            RecompMod::RegisterExecutableRange(section.address, section.address + section.size, "PAL DOL text");
}

std::vector<std::pair<uint32_t, uint32_t>> ValidateRel(FILE* file)
{
    if (Length(file) != relLength) throw std::runtime_error("Invalid linked PAL REL length");
    std::array<uint8_t, 24> header;
    Read(file, 0, header.data(), header.size());
    const auto count = BigEndian::Read32(header.data() + 0x0c);
    const auto table = BigEndian::Read32(header.data() + 0x10);
    if (!count || count > 256 || table < 0x48 || uint64_t(table) + count * 8 > relLength)
        throw std::runtime_error("Invalid linked PAL REL section table");

    std::array<uint8_t, 256 * 8> sections;
    Read(file, table, sections.data(), count * 8);
    std::vector<std::pair<uint32_t, uint32_t>> executable;
    for (unsigned i = 0; i < count; ++i) {
        const auto flags = BigEndian::Read32(sections.data() + i*8);
        const auto size = BigEndian::Read32(sections.data() + i*8 + 4);
        const auto offset = flags & ~1u;
        if ((offset && uint64_t(offset) + size > relLength) || ((flags & 1) && size && !offset))
            throw std::runtime_error("Linked PAL REL section is outside the image");
        if ((flags & 1) && size) executable.emplace_back(relBase + offset, relBase + offset + size);
    }
    if (executable.empty()) throw std::runtime_error("PAL REL has no executable section");
    return executable;
}
}

extern "C" void mkw_install_staged_rel()
{
    RecordBootProgress("loading Wii game module");
    auto file = Open("StaticR.linked.rel");
    const auto executable = ValidateRel(file.get());
    Read(file.get(), 0, Memory::GetPointer(relBase, relLength), relLength);
    for (const auto& [begin, end] : executable)
        RecompMod::RegisterExecutableRange(begin, end, "PAL StaticR.rel text");
    RecordBootProgress("loaded Wii game module");
}

int main()
{
    const char* phase = "starting PSP application";
    RecordBootProgress(phase, "w");
#if defined(MKW_PSP_BOOT_SAMPLER) || defined(MKW_PSP_QA_PERF)
    RecordBootHeap(phase);
#endif
    const auto beginPhase = [&phase](const char* name) {
        phase = name;
        RecordBootProgress(phase);
#if defined(MKW_PSP_BOOT_SAMPLER) || defined(MKW_PSP_QA_PERF)
        RecordBootHeap(phase);
#endif
    };
    pspDebugScreenInit();
    try {
#if defined(MKW_PSP_BANKED) && defined(MKW_PSP_QA_PERF)
        if (auto* marker = std::fopen("qa-clock-333", "rb")) {
            std::fclose(marker);
            const int result = scePowerSetClockFrequency(333, 333, 166);
            char line[120];
            std::snprintf(line, sizeof(line), "[psp qa] clock request=%d cpu=%d bus=%d MHz",
                          result, scePowerGetCpuClockFrequencyInt(),
                          scePowerGetBusClockFrequencyInt());
            RecordBootProgress(line);
            std::fprintf(stderr, "%s\n", line);
        }
#endif
        beginPhase("locating staged Wii files");
        {
            auto rel = Open("StaticR.linked.rel");
            ValidateRel(rel.get());
        }
        // Release temporary registration tables before reserving Wii RAM.
        beginPhase("finalizing translated dispatch");
        TranslatedFunctionRegistry::Finalize();
        const auto config = Memory::Config::WiiDefaults();
        beginPhase("allocating Wii guest memory");
        Memory::Init(config);
        beginPhase("loading Wii executable");
        LoadDol();
        beginPhase("initializing Wii guest state");
        SystemBridge::SeedLowMemDefaults(config);
        beginPhase("initializing the guest scheduler");
        Fiber::GuestFiberManager::Initialize();
        InitializePersistentCpuContext();
#if defined(MKW_PSP_BANKED)
        beginPhase("initializing the PSP code cache");
        ResidentBankMap map;
        PspCode::Banks banks("StaticR.banks");
        // Suspended guest fibers retain their active call frames and banks.
        // Allocate bank storage on demand as more fibers enter the root scene.
        constexpr size_t slotCount = 32;
        size_t preferredSlots = slotCount;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
        // Keep the 12-slot baseline available for controlled memory/performance A/B tests.
        if (auto* marker = std::fopen("qa-small-bank-cache", "rb")) {
            std::fclose(marker);
            preferredSlots = std::min<size_t>(12, slotCount);
            RecordBootProgress("QA: preferring 12 code banks until race load");
        }
        if (auto* marker = std::fopen("qa-menu-bank20", "rb")) {
            std::fclose(marker);
            preferredSlots = std::min<size_t>(20, slotCount);
            RecordBootProgress("QA: preferring 20 code banks during menu navigation");
        }
        if (auto* marker = std::fopen("qa-menu-bank24", "rb")) {
            std::fclose(marker);
            preferredSlots = std::min<size_t>(24, slotCount);
            RecordBootProgress("QA: preferring 24 code banks during menu navigation");
        }
#endif
        PspCode::BankCache cache(banks, preferredSlots, slotCount, map.gpDelta, map.base,
                                 ResidentBankMap::Resolve, &map);
        PspCode::SetActiveBankCache(cache);
        // Let UI and renderer allocations reclaim inactive translated code.
        // Active banks can contain return addresses from suspended Wii threads.
        const auto previousNewHandler = std::set_new_handler([] {
            if (PspCode::PspReleaseIdleCodeBank()) return;
#if defined(MKW_PSP_BOOT_TRACE)
            static int lastFrame = -1;
            if (lastFrame != g_gxFrameCount) {
                lastFrame = g_gxFrameCount;
                std::fprintf(stderr,
                             "[psp] allocation exhausted at guest=%08lx; frame=%d free=%d max=%d bytes\n",
                             static_cast<unsigned long>(RecompMod::g_currentTranslatedExecutionAddress),
                             g_gxFrameCount, sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize());
                PspCode::LogActiveCodeBanks();
                std::fflush(stderr);
            }
#endif
            throw std::bad_alloc();
        });
        const struct RestoreNewHandler {
            std::new_handler previous;
            ~RestoreNewHandler() { std::set_new_handler(previous); }
        } restoreNewHandler{previousNewHandler};
#endif
        auto& cpu = GetPersistentCpuContext();
        cpu.gpr[1] = 0x81700000u;
        cpu.pc = kDefaultEntryAddress;
        CpuContextScope scope(&cpu);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_BOOT_SAMPLER)
        BootTrace trace{&cpu, &RecompMod::g_currentTranslatedExecutionAddress, sceKernelGetThreadId()};
        const SceUID tracer = sceKernelCreateThread("WiiBootTrace", TraceBoot, 0x18, 16 * 1024,
                                                    PSP_THREAD_ATTR_USER, nullptr);
        const int started = tracer >= 0 ? sceKernelStartThread(tracer, sizeof(trace), &trace) : tracer;
        char samplerStatus[104];
        std::snprintf(samplerStatus, sizeof(samplerStatus), "boot sampler created=%d start=%d boot_thread=%d",
                      tracer, started, trace.bootThread);
        RecordBootProgress(samplerStatus);
#endif
        beginPhase("running Wii startup");
        InvokeIndirectCpu(kDefaultEntryAddress, &cpu);
        beginPhase("Wii startup returned");
    } catch (const std::exception& error) {
#if defined(MKW_PSP_BOOT_SAMPLER)
        PspFlushBootEpilogue();
#endif
        RecordBootProgress(error.what());
        ShowRuntimeFatalPopup(phase, error.what());
        sceKernelDelayThread(5000000);
    }
    sceKernelExitGame();
    return 0;
}
