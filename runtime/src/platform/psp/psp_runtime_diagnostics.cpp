#include "guest_abi/cpu_context.h"
#include "guest_abi/guest_region.h"
#include "memory.h"
#include "ppc_runtime.h"
#include "system_bridge.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <pspdebug.h>

extern "C" const uint8_t kMkwGuestRegion = static_cast<uint8_t>(GuestRegion::Id::Pal);

namespace {
void WriteLine(FILE* file, std::string_view text)
{
    if (!text.empty()) std::fwrite(text.data(), 1, text.size(), file);
    std::fputc('\n', file);
}

void WriteCpu(FILE* file, const CpuContext* cpu)
{
    if (!cpu) return;
    std::fprintf(file, "Guest PC=%08lx LR=%08lx CTR=%08lx CR=%08lx\n",
                 static_cast<unsigned long>(cpu->pc), static_cast<unsigned long>(cpu->lr),
                 static_cast<unsigned long>(cpu->ctr), static_cast<unsigned long>(cpu->cr));
    for (unsigned i = 0; i < 32; ++i)
        std::fprintf(file, "r%02u=%08lx%c", i, static_cast<unsigned long>(cpu->gpr[i]),
                     (i % 4 == 3) ? '\n' : ' ');
    if (cpu->lr == 0x80820c84u) {
        const uint32_t object = cpu->gpr[28];
        uint32_t director = 0, transformator = 0, holders = 0, holder = 0;
        const bool directorRead = Memory::Contains(object, 12) &&
            Memory::TryRead32(object + 8, director);
        const bool transformatorRead = directorRead && director &&
            Memory::Contains(director, 0x2c) && Memory::TryRead32(director + 0x28, transformator);
        const bool holdersRead = transformatorRead && transformator &&
            Memory::Contains(transformator, 0x28) && Memory::TryRead32(transformator + 0x24, holders);
        const uint32_t kind = cpu->gpr[30];
        const bool holderRead = holdersRead && holders && kind < 32 &&
            Memory::Contains(holders, (kind + 1) * 4) &&
            Memory::TryRead32(holders + kind * 4, holder);
        std::fprintf(file, "Object animation kind=%u object=%08x director=%08x(%d) "
                     "transformator=%08x(%d) holders=%08x(%d) holder=%08x(%d)\n",
                     kind, object, director, directorRead, transformator, transformatorRead,
                     holders, holdersRead, holder, holderRead);
    }
    uint32_t stack = cpu->gpr[1];
    for (unsigned depth = 0; depth < 12; ++depth) {
        uint32_t callerStack;
        uint32_t returnAddress;
        if (!Memory::TryRead32(stack, callerStack) || callerStack <= stack ||
            callerStack > UINT32_MAX - 4 || !Memory::TryRead32(callerStack + 4, returnAddress))
            break;
        std::fprintf(file, "Guest stack %08lx return=%08lx\n",
                     static_cast<unsigned long>(callerStack), static_cast<unsigned long>(returnAddress));
        stack = callerStack;
    }
}

void PrintScreen(std::string_view message)
{
    if (message.empty()) return;
    const auto count = static_cast<int>(std::min<size_t>(message.size(), 300));
    pspDebugScreenPrintf("%.*s\n", count, message.data());
}
}

void WriteFatalLog(std::string_view reason)
{
    RuntimeCrash::WriteCrashArtifacts(reason, {}, nullptr);
}

void SetRuntimeExitCode(int code)
{
    if (code) std::fprintf(stderr, "WiiCompiled exit status: %d\n", code);
}

void MarkFatalErrorReported()
{
    // There is no desktop error dialog or exit-time repeat report on PSP.
    std::fflush(stderr);
}

void ShowRuntimeFatalPopup(std::string_view category, std::string_view details) noexcept
{
    RuntimeCrash::WriteCrashArtifacts(category, details, nullptr);
    pspDebugScreenInit();
    PrintScreen(category);
    PrintScreen(details);
}

namespace RuntimeCrash {
[[noreturn]] void FatalMissingGuestTarget(uint32_t target, CpuContext* cpu) noexcept
{
    WriteCrashArtifacts("Missing guest function", {}, &target);
    SystemBridge::DumpCpuState(cpu);
    if (cpu) {
        if (FILE* file = std::fopen("wiicompiled-crash.log", "a")) {
            const uint32_t object = cpu->gpr[3];
            uint32_t vtable = 0;
            const bool hasVtable = Memory::TryRead32(object, vtable);
            std::fprintf(file, "Indirect call context: r3=%08lx r5=%08lx r6=%08lx r30=%08lx r31=%08lx\n",
                         static_cast<unsigned long>(object),
                         static_cast<unsigned long>(cpu->gpr[5]),
                         static_cast<unsigned long>(cpu->gpr[6]),
                         static_cast<unsigned long>(cpu->gpr[30]),
                         static_cast<unsigned long>(cpu->gpr[31]));
            std::fprintf(file, "Object words:");
            for (unsigned i = 0; i < 12; ++i) {
                uint32_t word = 0;
                if (!Memory::TryRead32(object + i * 4, word)) break;
                std::fprintf(file, " %08lx", static_cast<unsigned long>(word));
            }
            std::fputc('\n', file);
            if (cpu->lr == 0x80555cbcu) {
                const uint32_t modelTransformator = cpu->gpr[28];
                const uint32_t list = modelTransformator + 16;
                uint32_t listHead = 0;
                uint32_t listTail = 0;
                uint32_t listMetadata = 0;
                Memory::TryRead32(list, listHead);
                Memory::TryRead32(list + 4, listTail);
                Memory::TryRead32(list + 8, listMetadata);
                const uint16_t listCount = static_cast<uint16_t>(listMetadata >> 16);
                const uint16_t nodeOffset = static_cast<uint16_t>(listMetadata);
                std::fprintf(file, "ModelTransformator %08lx animation list %08lx: head=%08lx tail=%08lx count=%u nodeOffset=%u\n",
                             static_cast<unsigned long>(modelTransformator),
                             static_cast<unsigned long>(list), static_cast<unsigned long>(listHead),
                             static_cast<unsigned long>(listTail), static_cast<unsigned>(listCount),
                             static_cast<unsigned>(nodeOffset));
                for (uint32_t address : {0x808b4458u, 0x808b4480u}) {
                    std::fprintf(file, "Expected animation vtable %08lx:",
                                 static_cast<unsigned long>(address));
                    for (unsigned i = 0; i < 12; ++i) {
                        uint32_t method = 0;
                        if (!Memory::TryRead32(address + i * 4, method)) {
                            std::fputs(" (unreadable)", file);
                            break;
                        }
                        std::fprintf(file, " %08lx", static_cast<unsigned long>(method));
                    }
                    std::fputc('\n', file);
                }
            }
            std::fprintf(file, "Vtable %08lx%s:", static_cast<unsigned long>(vtable),
                         hasVtable ? "" : " (unreadable)");
            if (hasVtable) {
                for (unsigned i = 0; i < 24; ++i) {
                    uint32_t method = 0;
                    if (!Memory::TryRead32(vtable + i * 4, method)) break;
                    std::fprintf(file, " %08lx", static_cast<unsigned long>(method));
                }
            }
            std::fputc('\n', file);
            std::fclose(file);
        }
    }
    std::abort();
}

void WriteCrashArtifacts(std::string_view reason, std::string_view detail,
                         const uint32_t* target) noexcept
{
    FILE* file = std::fopen("wiicompiled-crash.log", "a");
    FILE* output = file ? file : stderr;
    WriteLine(output, reason);
    if (!detail.empty()) WriteLine(output, detail);
    if (target) std::fprintf(output, "Guest target=%08lx\n", static_cast<unsigned long>(*target));
    if (file) std::fclose(file);
}
}

void SystemBridge::DumpCpuState(const CpuContext* cpu)
{
    FILE* file = std::fopen("wiicompiled-crash.log", "a");
    WriteCpu(file ? file : stderr, cpu);
    if (file) std::fclose(file);
}

extern "C" void DumpHostStackTraceForRuntimeHelper()
{
    // PSP has no host unwind reporter. Capture the guest register state.
    SystemBridge::DumpCpuState(TryGetCpuContext());
}
