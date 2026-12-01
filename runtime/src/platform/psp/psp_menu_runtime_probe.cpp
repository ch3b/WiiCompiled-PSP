// Opt-in final-link probe for the PSP toolchain's emulated TLS and soft double.
#include <cstdint>
#include <cstdio>
#include <pspkernel.h>
#if defined(MKW_PSP_COUNT_SOFT_DOUBLE)
#include <pthread.h>
#endif

extern "C" void* __real___emutls_get_address(void*);
extern char cpuDescriptor[] asm("__emutls_v.g_currentCpuContext");
extern char executionDescriptor[] asm("__emutls_v._ZN9RecompMod35g_currentTranslatedExecutionAddressE");
extern char niDescriptor[] asm("__emutls_v.g_mkwHostNiActive");
extern char thresholdDescriptor[] asm("__emutls_v.g_mkwNiFlushThreshold");

namespace {
struct GuestSlot {
    void* descriptor;
    void* address = nullptr;
    uint32_t calls = 0;
};

GuestSlot cpuSlot{cpuDescriptor};
GuestSlot executionSlot{executionDescriptor};
GuestSlot niSlot{niDescriptor};
GuestSlot thresholdSlot{thresholdDescriptor};
unsigned fastSlots;
SceUID ownerThread;
uint32_t lookups, fastHits, doubleOps, widenOps, narrowOps, pthreadGets;

// Resolve once on the scheduler thread before any lookups can hit the fast path.
void Prime(GuestSlot& slot, unsigned mask)
{
    if (fastSlots & mask) slot.address = __real___emutls_get_address(slot.descriptor);
}

void* Lookup(GuestSlot& slot, unsigned mask)
{
    ++slot.calls;
    if (fastSlots & mask) {
        ++fastHits;
        return slot.address;
    }
    return __real___emutls_get_address(slot.descriptor);
}
}

extern "C" void* __wrap___emutls_get_address(void* descriptor)
{
    ++lookups;
    if (descriptor == cpuSlot.descriptor) return Lookup(cpuSlot, 1);
    if (descriptor == executionSlot.descriptor) return Lookup(executionSlot, 2);
    if (descriptor == niSlot.descriptor) return Lookup(niSlot, 4);
    if (descriptor == thresholdSlot.descriptor) return Lookup(thresholdSlot, 4);
    return __real___emutls_get_address(descriptor);
}

namespace {
[[gnu::noinline, gnu::noipa]] void* BenchmarkLookup(void* descriptor)
{
    return __real___emutls_get_address(descriptor);
}

void BenchmarkTls()
{
    auto* marker = std::fopen("qa-bench-guest-tls", "rb");
    if (!marker) return;
    std::fclose(marker);
    constexpr unsigned iterations = 10000;
    void* volatile sink = nullptr;
    const auto start = sceKernelGetSystemTimeLow();
    for (unsigned i = 0; i < iterations; ++i) sink = BenchmarkLookup(cpuDescriptor);
    const auto elapsed = sceKernelGetSystemTimeLow() - start;
    char line[128];
    std::snprintf(line, sizeof(line), "[psp tls microbench] calls=%u elapsed_us=%u\n", iterations, elapsed);
    std::fputs(line, stderr);
    (void)sink;
}
}

extern "C" void PspReportMenuRuntimeProbe(unsigned shown)
{
    // Activate after boot on the scheduler thread. Preserve the original TLS
    // storage so fiber switches and code linked without wrapping share it.
    if (shown == 15) {
        BenchmarkTls();
        if (auto* file = std::fopen("qa-fast-guest-tls", "r")) {
            unsigned value;
            if (std::fscanf(file, "%u", &value) == 1) fastSlots = value & 7u;
            std::fclose(file);
        }
    }
    if (shown == 15 && fastSlots) {
        ownerThread = sceKernelGetThreadId();
        Prime(cpuSlot, 1);
        Prime(executionSlot, 2);
        Prime(niSlot, 4);
        Prime(thresholdSlot, 4);
    }
    if (fastSlots && ownerThread != sceKernelGetThreadId()) {
        fastSlots = 0;
        std::fputs("[psp menu runtime] changed scheduler thread, disabled fast TLS\n", stderr);
    }
    char line[256];
    std::snprintf(line, sizeof(line),
        "[psp menu runtime] shown=%u slots=%u emutls=%u fast=%u cpu=%u execution=%u ni=%u threshold=%u double=%u widen=%u narrow=%u pthread_get=%u\n",
        shown, fastSlots, lookups, fastHits, cpuSlot.calls, executionSlot.calls,
        niSlot.calls, thresholdSlot.calls, doubleOps, widenOps, narrowOps, pthreadGets);
    std::fputs(line, stderr);
    lookups = fastHits = cpuSlot.calls = executionSlot.calls = niSlot.calls = thresholdSlot.calls = 0;
    doubleOps = widenOps = narrowOps = pthreadGets = 0;
}

#if defined(MKW_PSP_COUNT_SOFT_DOUBLE)
extern "C" void* __real_pthread_getspecific(pthread_key_t key);
extern "C" void* __wrap_pthread_getspecific(pthread_key_t key)
{
    ++pthreadGets;
    return __real_pthread_getspecific(key);
}

#define WRAP_BINARY(name) \
    extern "C" double __real_##name(double, double); \
    extern "C" double __wrap_##name(double a, double b) { ++doubleOps; return __real_##name(a, b); }
WRAP_BINARY(__adddf3)
WRAP_BINARY(__subdf3)
WRAP_BINARY(__muldf3)
WRAP_BINARY(__divdf3)
#undef WRAP_BINARY

extern "C" double __real___extendsfdf2(float);
extern "C" double __wrap___extendsfdf2(float value) { ++widenOps; return __real___extendsfdf2(value); }
extern "C" float __real___truncdfsf2(double);
extern "C" float __wrap___truncdfsf2(double value) { ++narrowOps; return __real___truncdfsf2(value); }
#endif
