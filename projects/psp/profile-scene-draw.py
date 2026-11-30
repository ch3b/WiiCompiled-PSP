#!/usr/bin/env python3
"""Add targeted timing around the translated scene draw call sites."""

import sys
from pathlib import Path


SCOPES = {
    "scene": ("80564D60", {
        "MKW_STATIC_TRANSLATED_CALL(0x805624CCu, func_805624CC, ctx);": ("0x805624CCu",),
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
        "MKW_STATIC_TRANSLATED_CALL(0x80562520u, func_80562520, ctx);": ("0x80562520u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805635E4u, func_805635E4, ctx);": ("0x805635E4u",),
    }),
    "menu": ("8059F508", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
        "InvokeDirectCpu<0x80622764u>(ctx);": ("0x8059F564u", "0x8059F590u"),
        "InvokeDirectCpu<0x80565DA0u>(ctx);": ("0x80565DA0u", "0x80565DA0u"),
    }),
    "section": ("80622764", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr", "ctr"),
        "MKW_STATIC_TRANSLATED_CALL(0x8060235Cu, func_8060235C, ctx);": ("0x8060235Cu", "0x8060235Cu"),
    }),
}


def instrument(source, scope="scene"):
    address, calls = SCOPES[scope]
    start = f'#line 1 "func_{address}.cpp"\n'
    before, tail = source.split(start)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]
    for phase, targets in calls.items():
        parts = body.split(phase)
        if len(parts) != len(targets) + 1:
            raise ValueError(f"unexpected draw phase: {phase}")
        body = parts[0] + "".join(
            f"{{\n        ScenePhaseTimer phaseTimer({target});\n        {phase}\n    }}{part}"
            for target, part in zip(targets, parts[1:])
        )
    logger = LOGGER if scope == "scene" else LOGGER.replace("RecordScenePhase", f"RecordScenePhase{scope.title()}")
    return before + logger + start + body + after


def instrument_control_sort(source, exact):
    start = '#line 1 "func_805C2948.cpp"\n'
    before, tail = source.split(start)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]

    def replace(original, replacement):
        nonlocal body
        if body.count(original) != 1:
            raise ValueError(f"unexpected control sort phase: {original}")
        body = body.replace(original, replacement)

    replace("    goto loc_805C2948;",
            "    const uint64_t sortStart = sceKernelGetSystemTimeWide();\n    goto loc_805C2948;")
    replace("loc_805C2A00:\n{", """loc_805C2A00:
{
    RecordScenePhaseSort(0x805c2948u, sceKernelGetSystemTimeWide() - sortStart);""")
    if exact:
        replace("    const uint64_t sortStart", """    uint32_t z0 = 0, z1 = 0;
    bool readZ0 = false, readZ1 = false;
    const uint64_t sortStart""")
        replace("    f1.d = MemoryInline::FlatReadFloat32((r8 + 124));",
                "    z1 = MemoryInline::FlatRead32(r8 + 124);\n    readZ1 = true;")
        replace("    f0.d = MemoryInline::FlatReadFloat32((r5 + 124));",
                "    z0 = MemoryInline::FlatRead32(r5 + 124);\n    readZ0 = true;")
        replace("    SetCRFloatResident(cr, 0, f0.d, f1.d);", "    SetCRSingleBitsResident(cr, 0, z0, z1);")
        replace("    f1.d = f0.d;", "    z1 = z0;")
        replace("    RecordScenePhaseSort", """    if (readZ0) f0.d = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(z0));
    if (readZ1) f1.d = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(z1));
    RecordScenePhaseSort""")
    logger = LOGGER.replace("RecordScenePhase", "RecordScenePhaseSort")
    return before + logger + start + body + after


LOGGER = r"""
#include <cstdio>
#include <pspthreadman.h>
extern "C" int g_gxFrameCount;
namespace {
void __attribute__((noinline)) RecordScenePhase(uint32_t target, uint64_t elapsed) {
    struct Phase { uint32_t target, calls; uint64_t micros; };
    static Phase phases[32]{};
    for (Phase& phase : phases) {
        if (phase.target != 0 && phase.target != target)
            continue;
        phase.target = target;
        phase.micros += elapsed;
        if (++phase.calls % 32 == 0) {
            char line[144];
            std::snprintf(line, sizeof(line),
                          "[psp scene phase] frame=%d target=%08x calls=%u micros=%llu\n",
                          g_gxFrameCount, target, phase.calls,
                          static_cast<unsigned long long>(phase.micros));
            std::fputs(line, stderr);
        }
        return;
    }
}
struct ScenePhaseTimer {
    uint32_t target;
    uint64_t start = sceKernelGetSystemTimeWide();
    __attribute__((always_inline)) ~ScenePhaseTimer() {
        RecordScenePhase(target, sceKernelGetSystemTimeWide() - start);
    }
};
}
"""


if __name__ == "__main__":
    scope = sys.argv[3] if len(sys.argv) == 4 else "scene"
    source, output = map(Path, sys.argv[1:3])
    content = source.read_text()
    if scope in ("sort", "exact-sort"):
        output.write_text(instrument_control_sort(content, scope == "exact-sort"))
    else:
        output.write_text(instrument(content, scope))
