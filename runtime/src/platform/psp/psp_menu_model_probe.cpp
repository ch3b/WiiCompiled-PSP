// QA probes at the original translated render call sites.
#include "psp_menu_timing.h"
#include "memory.h"

namespace {
bool HasMarker(const char* path)
{
    auto* file = std::fopen(path, "rb");
    if (!file) return false;
    std::fclose(file);
    return true;
}

bool IsSelectClass()
{
    uint32_t manager, section, sectionId, layers, top, page;
    return Memory::TryRead32(0x809c1e38u, manager) && manager &&
        Memory::TryRead32(manager, section) && section &&
        Memory::TryRead32(section, sectionId) && sectionId == 0x48 &&
        Memory::TryRead32(section + 892, layers) && layers > 0 && layers <= 10 &&
        Memory::TryRead32(section + 852 + (layers - 1) * 4, top) && top &&
        Memory::TryRead32(top + 4, page) && page == 0x6a;
}
}

extern "C" bool PspQaBypassClassLayout()
{
    static const bool enabled = HasMarker("qa-bypass-class-layout");
    return enabled && IsSelectClass();
}

extern "C" void PspMeasureMenuModelPass(uint32_t target, void (*draw)(uint32_t, void*), void* context)
{
    if (target != 0x8059ED68u) {
        draw(target, context);
        return;
    }
    static const bool skip = HasMarker("qa-bypass-class-models");
    if (skip && IsSelectClass()) {
        ++PspMenuTiming::modelSkips;
        return;
    }
    const auto previousDraws = PspMenuTiming::nativeDraw.calls;
    {
        PSP_TIME_SCOPE(modelPass);
        draw(target, context);
    }
    PspMenuTiming::modelDraws += PspMenuTiming::nativeDraw.calls - previousDraws;
}
