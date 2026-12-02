#include "host_context.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(MKW_PSP_RUNTIME)
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#if defined(MKW_PSP_BOOT_SAMPLER)
#include <array>
#include <cstring>
#include <pspthreadman.h>
#include "guest_abi/psp_boot_trace_points.h"
extern "C" int g_gxFrameCount;
extern "C" {
volatile uint32_t g_pspFiberSwitchPhase = 0;
}
#endif

extern "C" void mkw_psp_co_switch(void** sourceSp, void* targetSp);
extern "C" void* mkw_psp_co_init(void* stackTop, void (*entry)(void*), void* argument);
#if defined(MKW_PSP_BOOT_SAMPLER)
extern "C" void mkw_psp_co_probe_entry(void*);
#endif
extern "C" bool PspReleaseIdleCodeBank() noexcept __attribute__((weak));
#elif defined(__APPLE__) && defined(__aarch64__)
#include <sys/mman.h>
#include <unistd.h>

extern "C" void mkw_co_switch(void** targetSp, void** sourceSp);
extern "C" void* mkw_co_init(void* stackTop, void (*entry)(void*), void* argument);
#elif defined(__linux__) || (defined(__APPLE__) && defined(__x86_64__))
#include <libco.h>

#include <cstdlib>
#include <unordered_map>
#else
#error "HostContext needs a supported cooperative-context backend"
#endif

namespace HostContext {

#if defined(_WIN32)

namespace {
thread_local bool g_convertedScheduler = false;
}

bool InitializeScheduler(Handle* scheduler)
{
    void* context = ConvertThreadToFiber(nullptr);
    g_convertedScheduler = context != nullptr;
    if (!context) {
        context = GetCurrentFiber();
    }
    *scheduler = context;
    return context != nullptr;
}

void ShutdownScheduler(Handle scheduler)
{
    if (scheduler && g_convertedScheduler) {
        ConvertFiberToThread();
    }
    g_convertedScheduler = false;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    return CreateFiber(stackSize, entry, argument);
}

void Destroy(Handle context)
{
    if (context) {
        DeleteFiber(context);
    }
}

bool IsCurrent(Handle context)
{
    return context != nullptr && GetCurrentFiber() == context;
}

void Switch(Handle target)
{
    SwitchToFiber(target);
}

#elif defined(MKW_PSP_RUNTIME)

namespace {
struct Context {
    void* savedStack = nullptr;
    std::unique_ptr<std::byte[]> stack;
};

// All guest fibers run cooperatively on the scheduler's PSP thread.
Context* current = nullptr;

#if defined(MKW_PSP_BOOT_SAMPLER)
struct EntryProbe {
    void* schedulerStack = nullptr;
    uint32_t result = 0;
    bool testKernelCall = false;
};

void ProbeFiberEntry(void* argument)
{
    auto& probe = *static_cast<EntryProbe*>(argument);
    probe.result = 1;
    if (probe.testKernelCall) {
        probe.result = sceKernelGetSystemTimeLow();
    }
    void* probeStack = nullptr;
    mkw_psp_co_switch(&probeStack, probe.schedulerStack);
    std::abort();
}
#endif
}

bool InitializeScheduler(Handle* scheduler)
{
    if (!scheduler || current) return false;
#if defined(MKW_PSP_BOOT_SAMPLER)
    // Check the plain Allegrex handoff on reserved stack space without
    // callbacks, library calls or kernel APIs on the temporary stack.
    alignas(16) std::byte probeStack[512];
    void* originalStack = nullptr;
    volatile uint32_t reached = 0;
    auto* frame = static_cast<uint32_t*>(mkw_psp_co_init(
        probeStack + sizeof(probeStack), mkw_psp_co_probe_entry, nullptr));
    frame[0] = reinterpret_cast<uintptr_t>(&originalStack);
    frame[1] = reinterpret_cast<uintptr_t>(&reached);
    frame[10] = reinterpret_cast<uintptr_t>(&mkw_psp_co_probe_entry);
    PspTraceBootEpilogue(PspBootTracePoint::HostFiberProbeStart,
                        reinterpret_cast<uintptr_t>(frame), frame[10]);
    mkw_psp_co_switch(&originalStack, frame);
    PspTraceBootEpilogue(PspBootTracePoint::HostFiberProbeReturned,
                        reinterpret_cast<uintptr_t>(originalStack), reached);
    if (reached != 1) return false;
#endif
    current = new (std::nothrow) Context();
    *scheduler = current;
    return current != nullptr;
}

void ShutdownScheduler(Handle scheduler)
{
    if (!scheduler || scheduler != current) std::abort();
    delete current;
    current = nullptr;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    if (!current || !entry || stackSize < 4096 || stackSize > 16 * 1024 * 1024)
        return nullptr;
    std::unique_ptr<Context> context(new (std::nothrow) Context());
    if (!context) return nullptr;
    context->stack.reset(new (std::nothrow) std::byte[stackSize]);
    while (!context->stack && PspReleaseIdleCodeBank && PspReleaseIdleCodeBank())
        context->stack.reset(new (std::nothrow) std::byte[stackSize]);
    if (!context->stack) return nullptr;
    const auto top = reinterpret_cast<std::uintptr_t>(context->stack.get() + stackSize);
    context->savedStack = mkw_psp_co_init(reinterpret_cast<void*>(top & ~std::uintptr_t{15}),
                                         entry, argument);
    return context.release();
}

void Destroy(Handle context)
{
    if (context && context == current) std::abort();
    delete static_cast<Context*>(context);
}

bool IsCurrent(Handle context) { return context && context == current; }

void Switch(Handle target)
{
    auto* next = static_cast<Context*>(target);
    if (!next || !current) std::abort();
    if (next == current) return;
    if (!next->savedStack) std::abort();
    auto* previous = current;
#if defined(MKW_PSP_BOOT_SAMPLER)
    if (g_gxFrameCount == 0) {
        // Offsets in the Allegrex context frame saved by co_switch.S.
        auto* words = static_cast<uint32_t*>(next->savedStack);
        PspTraceBootEpilogue(PspBootTracePoint::HostFiberSavedStack,
                            reinterpret_cast<uintptr_t>(words), words[10]);
        PspTraceBootEpilogue(PspBootTracePoint::HostFiberSavedRegisters, words[9], words[11]);
        static bool testedHeapStack = false;
        if (!testedHeapStack && next->stack) {
            testedHeapStack = true;
            // Use the exact stack of the first guest fiber. Restore its
            // saved entry point and arguments before the real handoff.
            std::array<uint32_t, 24> savedFrame;
            std::memcpy(savedFrame.data(), words, sizeof(savedFrame));
            void* originalStack = nullptr;
            volatile uint32_t reached = 0;
            words[0] = reinterpret_cast<uintptr_t>(&originalStack);
            words[1] = reinterpret_cast<uintptr_t>(&reached);
            words[10] = reinterpret_cast<uintptr_t>(&mkw_psp_co_probe_entry);
            PspTraceBootEpilogue(PspBootTracePoint::HostFiberProbeStart,
                                reinterpret_cast<uintptr_t>(words), words[10]);
            mkw_psp_co_switch(&originalStack, words);
            std::memcpy(words, savedFrame.data(), sizeof(savedFrame));
            PspTraceBootEpilogue(PspBootTracePoint::HostFiberProbeReturned,
                                reinterpret_cast<uintptr_t>(originalStack), reached);
            if (reached != 1) std::abort();

            // Keep the original trampoline return PC and substitute only the
            // entry and argument, so this exercises the real C-call path.
            for (const bool testKernelCall : {false, true}) {
                EntryProbe probe{nullptr, 0, testKernelCall};
                words[0] = reinterpret_cast<uintptr_t>(&ProbeFiberEntry);
                words[1] = reinterpret_cast<uintptr_t>(&probe);
                PspTraceBootEpilogue(testKernelCall ? PspBootTracePoint::HostFiberKernelProbeStart
                                                   : PspBootTracePoint::HostFiberEntryProbeStart,
                                    words[10], words[0]);
                mkw_psp_co_switch(&probe.schedulerStack, words);
                std::memcpy(words, savedFrame.data(), sizeof(savedFrame));
                PspTraceBootEpilogue(testKernelCall ? PspBootTracePoint::HostFiberKernelProbeReturned
                                                   : PspBootTracePoint::HostFiberEntryProbeReturned,
                                    words[0], probe.result);
                if (!testKernelCall && probe.result != 1) std::abort();
            }
        }
    }
#endif
    current = next;
    mkw_psp_co_switch(&previous->savedStack, next->savedStack);
#if defined(MKW_PSP_BOOT_SAMPLER)
    if (g_gxFrameCount == 0)
        PspTraceBootEpilogue(PspBootTracePoint::HostFiberResume,
                            reinterpret_cast<uintptr_t>(current), reinterpret_cast<uintptr_t>(target));
#endif
}

#elif defined(__APPLE__) && defined(__aarch64__)

namespace {
struct Context {
    void* savedStackPointer = nullptr;
    void* stack = nullptr;
    std::size_t stackSize = 0;
};

// Guest scheduling is confined to the initialized main host thread. Keeping
// this as ordinary process state also avoids relying on Darwin TLS internals
// while executing on a manually managed stack.
Context* g_current = nullptr;
}

bool InitializeScheduler(Handle* scheduler)
{
    auto* context = new Context();
    g_current = context;
    *scheduler = context;
    return true;
}

void ShutdownScheduler(Handle scheduler)
{
    auto* context = static_cast<Context*>(scheduler);
    if (g_current == context) {
        g_current = nullptr;
    }
    delete context;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    auto* context = new Context();
    const std::size_t guardSize = static_cast<std::size_t>(getpagesize());
    const std::size_t totalSize = stackSize + guardSize;
    context->stack = mmap(nullptr, totalSize, PROT_READ | PROT_WRITE,
                          MAP_ANON | MAP_PRIVATE, -1, 0);
    if (context->stack == MAP_FAILED) {
        delete context;
        return nullptr;
    }
    // Fault on stack overflow instead of corrupting the preceding mapping.
    if (mprotect(context->stack, guardSize, PROT_NONE) != 0) {
        munmap(context->stack, totalSize);
        delete context;
        return nullptr;
    }
    context->stackSize = totalSize;

    auto* stackTop = static_cast<char*>(context->stack) + totalSize;
    context->savedStackPointer = mkw_co_init(stackTop, entry, argument);
    return context;
}

void Destroy(Handle context)
{
    auto* nativeContext = static_cast<Context*>(context);
    if (!nativeContext) {
        return;
    }
    if (nativeContext->stack) {
        munmap(nativeContext->stack, nativeContext->stackSize);
    }
    delete nativeContext;
}

bool IsCurrent(Handle context)
{
    return context != nullptr && context == g_current;
}

void Switch(Handle target)
{
    auto* destination = static_cast<Context*>(target);
    Context* source = g_current;
    if (!destination || destination == source) {
        return;
    }

    g_current = destination;
    mkw_co_switch(&destination->savedStackPointer, &source->savedStackPointer);
    g_current = source;
}

#elif defined(__linux__) || (defined(__APPLE__) && defined(__x86_64__))

namespace {
struct Context {
    cothread_t native = nullptr;
    Entry entry = nullptr;
    void* argument = nullptr;
    bool ownsNative = false;
};

thread_local Context* g_current = nullptr;
thread_local std::unordered_map<cothread_t, Context*> g_contexts;

void ContextEntry()
{
    const auto found = g_contexts.find(co_active());
    if (found == g_contexts.end() || !found->second || !found->second->entry) {
        std::abort();
    }

    Context* context = found->second;
    g_current = context;
    context->entry(context->argument);

    // A guest fiber must return through FiberProc's scheduler handoff. There
    // is no valid native caller to return to from libco's entry trampoline.
    std::abort();
}
} // namespace

bool InitializeScheduler(Handle* scheduler)
{
    auto* context = new Context();
    context->native = co_active();
    if (!context->native) {
        delete context;
        return false;
    }

    g_current = context;
    g_contexts.emplace(context->native, context);
    *scheduler = context;
    return true;
}

void ShutdownScheduler(Handle scheduler)
{
    auto* context = static_cast<Context*>(scheduler);
    if (!context) {
        return;
    }

    g_contexts.erase(context->native);
    if (g_current == context) {
        g_current = nullptr;
    }
    delete context;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    auto* context = new Context();
    context->entry = entry;
    context->argument = argument;
    context->native = co_create(static_cast<unsigned int>(stackSize), ContextEntry);
    context->ownsNative = context->native != nullptr;
    if (!context->native) {
        delete context;
        return nullptr;
    }

    g_contexts.emplace(context->native, context);
    return context;
}

void Destroy(Handle context)
{
    auto* nativeContext = static_cast<Context*>(context);
    if (!nativeContext) {
        return;
    }

    g_contexts.erase(nativeContext->native);
    if (nativeContext->ownsNative) {
        co_delete(nativeContext->native);
    }
    delete nativeContext;
}

bool IsCurrent(Handle context)
{
    return context != nullptr && context == g_current;
}

void Switch(Handle target)
{
    auto* destination = static_cast<Context*>(target);
    Context* source = g_current;
    if (!destination || destination == source) {
        return;
    }

    g_current = destination;
    co_switch(destination->native);
    g_current = source;
}

#endif

} // namespace HostContext
