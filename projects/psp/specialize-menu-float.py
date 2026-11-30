#!/usr/bin/env python3
"""Build a single-precision experiment or a timing probe for Pane::CalculateMtx."""

import argparse
import re
from pathlib import Path


def transform(source, profile=False, resolve_fields=False, optimize_o2=False):
    if optimize_o2:
        for address in ("80078EF0", "800791F0", "8007A970", "8007A990"):
            decl = f'extern "C" void func_{address}(CpuContext* MKW_RESTRICT ctx)\n{{'
            if source.count(decl) != 1:
                raise ValueError(f"unexpected layout routine definition {address}")
            source = source.replace(decl, decl.replace("void", '__attribute__((optimize("O2"))) void', 1))
        return source

    start = '#line 1 "func_80078EF0.cpp"\n'
    before, pane = source.split(start)
    end = pane.index("\n#line ")
    body, after = pane[:end], pane[end:]

    def replace(old, new):
        nonlocal body
        if body.count(old) != 1:
            raise ValueError(f"unexpected Pane::CalculateMtx translation near {old.splitlines()[0]}")
        body = body.replace(old, new, 1)

    if resolve_fields:
        # These guest object bases are established by the function prologue.
        # r30 becomes the list sentinel at loc_80079184, so only touch the
        # earlier block where it remains the original pane pointer.
        replace(
            "    r30 = r3;\n    r31 = r4;\n    r0 = (r6 & 1);",
            "    r30 = r3;\n    r31 = r4;\n    r0 = (r6 & 1);\n"
            "    paneBase = r30;\n    drawBase = r31;\n"
            "    paneFields = MemoryInline::ResolveRangeHost(r30, 0, 188u, true, false);\n"
            "    drawFields = MemoryInline::ResolveRangeHost(r31, 0, 81u, true, false);",
        )
        replace("    goto loc_80078EF0;",
                "    uint8_t* paneFields = nullptr;\n    uint8_t* drawFields = nullptr;\n"
                "    uint32_t paneBase = 0, drawBase = 0;\n"
                "    goto loc_80078EF0;")
        stop = body.index("loc_80079184:\n")
        pane_body, tail = body[:stop], body[stop:]
        for register, pointer, limit in ((30, "paneFields", 188), (31, "drawFields", 81)):
            def use_range(match):
                kind, offset_text = match.groups()
                offset = int(offset_text)
                width = {"8": 1, "16": 2, "32": 4, "Float32": 4}[kind]
                if offset + width > limit:
                    return match[0]
                return (f"MemoryInline::ReadResolved{kind}({pointer}, {offset}u, "
                        f"(r{register} + {offset}))")
            pane_body, sites = re.subn(
                rf"MemoryInline::FlatRead(8|16|32|Float32)\(\(r{register} \+ (\d+)\)\)",
                use_range, pane_body)
            if sites == 0:
                raise ValueError(f"missing readable object fields for r{register} in Pane::CalculateMtx")
        for register, pointer, base in ((30, "paneFields", "paneBase"), (31, "drawFields", "drawBase")):
            reload = f"    r{register} = ctx->gpr[{register}];"
            pane_body = pane_body.replace(reload, reload + f"\n    if (r{register} != {base}) {pointer} = nullptr;")
        return before + start + pane_body + tail + after

    if profile:
        replace(
            'void func_80078EF0(CpuContext* MKW_RESTRICT ctx)\n{',
            'void func_80078EF0(CpuContext* MKW_RESTRICT ctx)\n{\n    PaneTiming paneTiming;',
        )
        label = body.index("loc_8007918C:\n")
        dispatch = body.index("    InvokeIndirectCpu(ctr, ctx);", label)
        if dispatch > body.index("loc_800791A8:\n", label):
            raise ValueError("missing indirect child call in Pane::CalculateMtx")
        body = (body[:dispatch]
                + "    const uint64_t childStart = sceKernelGetSystemTimeWide();\n"
                + "    InvokeIndirectCpu(ctr, ctx);\n"
                + "    paneTiming.childMicros += sceKernelGetSystemTimeWide() - childStart;\n"
                + body[dispatch + len("    InvokeIndirectCpu(ctr, ctx);\n"):])
        return before + PANE_PROFILER + start + body + after

    replace(
        """    f3.d = MemoryInline::FlatReadFloat32((r1 + 8));
    f2.d = MemoryInline::FlatReadFloat32((r4 + 68));
    f1.d = MemoryInline::FlatReadFloat32((r1 + 12));
    f0.d = MemoryInline::FlatReadFloat32((r4 + 72));
    f2.d = PpcFmulsInline(f3.d, f2.d);
    f0.d = PpcFmulsInline(f1.d, f0.d);""",
        """    const uint32_t x = MemoryInline::FlatRead32(r1 + 8);
    const uint32_t sx = MemoryInline::FlatRead32(r4 + 68);
    const uint32_t y = MemoryInline::FlatRead32(r1 + 12);
    const uint32_t sy = MemoryInline::FlatRead32(r4 + 72);
    f3.d = PspWidenMenuSingle(x);
    f1.d = PspWidenMenuSingle(y);
    f2.d = PspMultiplyMenuSingles(x, sx);
    f0.d = PspMultiplyMenuSingles(y, sy);""",
    )
    for axis, offset in enumerate((56, 60, 64), start=120):
        replace(
            f"""    f1.d = MemoryInline::FlatReadFloat32((r2 + -29184));
    r3 = (r1 + 16);
    f0.d = MemoryInline::FlatReadFloat32((r30 + {offset}));
    r4 = {axis};
    f1.d = PpcFmulsInline(f1.d, f0.d);""",
            f"""    const uint32_t angleScale_{axis} = MemoryInline::FlatRead32(r2 - 29184);
    r3 = (r1 + 16);
    const uint32_t angle_{axis} = MemoryInline::FlatRead32(r30 + {offset});
    f0.d = PspWidenMenuSingle(angle_{axis});
    r4 = {axis};
    f1.d = PspMultiplyMenuSingles(angleScale_{axis}, angle_{axis});""",
        )

    helpers = """
#include "isa/psp_exact_single_mul.h"
namespace {
inline double PspWidenMenuSingle(uint32_t bits) {
    return PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(bits));
}

inline double PspMultiplyMenuSingles(uint32_t a, uint32_t b) {
    double result;
    if (PspTryMultiplyLoadedSingles(a, b, result))
        return result;
    return PpcFmulsInline(PspWidenMenuSingle(a), PspWidenMenuSingle(b));
}
}
"""
    if not re.search(r'#include .*', before):
        raise ValueError("expected generated shard includes")
    return before + helpers + start + body + after


PANE_PROFILER = """
#include <cstdio>
#include <pspthreadman.h>
namespace {
void __attribute__((noinline)) RecordPaneTiming(uint64_t duration, uint64_t childMicros) {
    static unsigned calls = 0;
    static uint64_t localMicros = 0;
    static uint64_t nestedMicros = 0;
    localMicros += duration - childMicros;
    nestedMicros += childMicros;
    if (++calls % 512 == 0) {
        char line[180];
        std::snprintf(line, sizeof(line),
                      "[psp pane] calls=%u outside_children_us=%llu child_dispatch_us=%llu\\n",
                      calls, static_cast<unsigned long long>(localMicros),
                      static_cast<unsigned long long>(nestedMicros));
        std::fputs(line, stderr);
    }
}

struct PaneTiming {
    uint64_t start = sceKernelGetSystemTimeWide();
    uint64_t childMicros = 0;

    __attribute__((always_inline)) ~PaneTiming() {
        RecordPaneTiming(sceKernelGetSystemTimeWide() - start, childMicros);
    }
};
}
"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--profile", action="store_true", help="Measure pane work and child calls")
    mode.add_argument("--resolve-fields", action="store_true", help="Reuse read-only mappings for pane and draw fields")
    mode.add_argument("--optimize-o2", action="store_true", help="Compile selected layout routines at -O2")
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_text(transform(args.source.read_text(), args.profile, args.resolve_fields, args.optimize_o2))
