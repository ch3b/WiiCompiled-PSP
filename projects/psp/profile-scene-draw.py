#!/usr/bin/env python3
"""Add targeted timing around the translated scene draw call sites."""

import sys
from pathlib import Path


def instrument(source):
    start = '#line 1 "func_80564D60.cpp"\n'
    before, tail = source.split(start)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]
    for phase in (
        "MKW_STATIC_TRANSLATED_CALL(0x805624CCu, func_805624CC, ctx);",
        "InvokeIndirectCpu(ctr, ctx);",
        "MKW_STATIC_TRANSLATED_CALL(0x80562520u, func_80562520, ctx);",
        "MKW_STATIC_TRANSLATED_CALL(0x805635E4u, func_805635E4, ctx);",
    ):
        if body.count(phase) != 1:
            raise ValueError(f"unexpected draw phase: {phase}")
        target = "ctr" if phase.startswith("InvokeIndirectCpu") else phase.split("(", 1)[1].split(",", 1)[0]
        body = body.replace(phase, f"{{\n        ScenePhaseTimer phaseTimer({target});\n        {phase}\n    }}")
    return before + LOGGER + start + body + after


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
    source, output = map(Path, sys.argv[1:])
    output.write_text(instrument(source.read_text()))
