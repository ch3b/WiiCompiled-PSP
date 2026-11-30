#!/usr/bin/env python3
"""Add bounded hardware trace points to the translated startup return."""

import argparse
from pathlib import Path

FUNCTION = '#line 1 "func_802435DC.cpp"'
NEXT = '#line 1 "func_802436E0.cpp"'


def instrument_inner(source):
    if source.count(FUNCTION) != 1 or source.count(NEXT) != 1:
        raise ValueError("expected uniquely identified startup functions")
    start = source.index(FUNCTION)
    finish = source.index(NEXT, start)
    body = source[start:finish]
    entry = 'extern "C" void func_802435DC(CpuContext* MKW_RESTRICT ctx)\n{\n'
    native_address = "static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)))"
    body = replace_once(body, entry, entry.replace('void ', '__attribute__((optimize("no-optimize-sibling-calls"))) void ', 1)
                        + checkpoint("InnerNativeEntryPc", "ctx->gpr[1]", native_address))
    marker = 'loc_802436C4:\n{\n'
    if body.count(marker) != 1:
        raise ValueError("expected the original 802436C4 epilogue")
    call = '    InvokeIndirectCpu(ctr, ctx);\n'
    after_lr = body.index('    ctx->lr = 0x802436C4u;')
    position = body.index(call, after_lr) + len(call)
    body = body[:position] + (
        '    PspTraceBootEpilogue(PspBootTracePoint::InnerVirtualReturn, ctx->gpr[1], ctx->lr);\n'
    ) + body[position:]
    for reg, offset in (("r0", 36), ("r31", 28), ("r30", 24), ("r29", 20)):
        line = f'    {reg} = MemoryInline::FlatRead32((r1 + {offset}));\n'
        start = body.index(marker)
        if body[start:].count(line) != 1:
            raise ValueError(f"expected one saved {reg} read")
        body = body[:start] + body[start:].replace(
            line,
            f'    PspTraceBootEpilogue(PspBootTracePoint::Inner{reg.upper()}Read, (r1 + {offset}), 0);\n'
            + line
            + f'    PspTraceBootEpilogue(PspBootTracePoint::Inner{reg.upper()}Done, (r1 + {offset}), {reg});\n',
            1,
        )
    epilogue = body.index(marker)
    ret = body.index('    return;', epilogue)
    body = body[:ret] + checkpoint("InnerNativeReturn", "r1", "r0") + (
        '    PspTraceBootEpilogue(PspBootTracePoint::InnerNativeExitPc, r1, '
        + native_address + ');\n'
    ) + body[ret:]
    start = source.index(FUNCTION)
    return source[:start] + DECLARATION + body + source[finish:]


def checkpoint(phase, address, value):
    return f'    PspTraceBootEpilogue(PspBootTracePoint::{phase}, {address}, {value});\n'


def replace_once(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f"expected one checkpoint anchor: {anchor.strip()}")
    return text.replace(anchor, replacement, 1)


def instrument_meter(source):
    label = '#line 1 "func_8023883C.cpp"'
    start = source.index(label)
    finish = source.index('#line 1 "func_80238A94.cpp"', start)
    body = source[start:finish]
    key = '    ctx->lr = 0x80238A78u;\n'
    prefix, body = body.split(key)
    call = '    InvokeDirectCpu<0x801AA58Cu>(ctx);\n'
    body = replace_once(body, call, checkpoint("MeterChildDispatch", "ctx->gpr[1]", "ctx->gpr[3]")
                        + "#if defined(MKW_PSP_BOOT_SAMPLER)\n"
                        + "    InvokeDirectCpu<0x801AA58Cu, true>(ctx);\n"
                        + "#else\n" + call + "#endif\n"
                        + checkpoint("MeterChildReturned", "ctx->gpr[1]", "ctx->lr"))
    restore = '    // inline leaf 0x800215C8 (15 guest instruction(s))\n'
    body = replace_once(body, restore, checkpoint("MeterRestoreStart", "r11 - 56", "r1") + restore)
    for offset in range(0, 56, 8):
        pair = f'        const auto resolved_pair = MemoryInline::ReadResolvedPair32(guest_range_1, {offset}u);\n'
        body = replace_once(body, pair,
                            checkpoint(f"MeterPair{offset}", f"r11 - 56 + {offset}", "0")
                            + pair)
    saved_lr = '    r0 = MemoryInline::FlatRead32((r1 + 84));\n'
    body = replace_once(body, saved_lr, checkpoint("MeterSavedLrRead", "r1 + 84", "0")
                        + saved_lr + checkpoint("MeterSavedLrDone", "r1 + 84", "r0"))
    body = replace_once(body, '    return;\n',
                        checkpoint("MeterNativeReturn", "r1", "r0") + '    return;\n')
    return source[:start] + DECLARATION + prefix + key + body + source[finish:]


def instrument_caller(source):
    key = '    ctx->lr = 0x800092D0u;\n'
    start = source.index(key)
    header = source.rindex('#line 1 "func_', 0, start)
    end = source.index('#line 1 "func_', start)
    body = source[header:end]
    call = '    MKW_STATIC_TRANSLATED_CALL(0x8023883Cu, func_8023883C, ctx);\n'
    body = replace_once(body, call, checkpoint("CallerMeterDispatch", "ctx->gpr[1]", "ctx->gpr[3]")
                        + call + checkpoint("CallerMeterReturned", "ctx->gpr[1]", "ctx->lr"))
    next_call = '    ctx->lr = 0x800092E8u;\n'
    if next_call in body:
        body = replace_once(body, next_call,
                            checkpoint("CallerNextVirtual", "ctx->gpr[1]", "ctx->lr") + next_call)
    return source[:header] + DECLARATION + body + source[end:]


DECLARATION = '#include "guest_abi/psp_boot_trace_points.h"\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", choices=("inner", "meter", "caller"), default="inner")
    parser.add_argument("shard", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    transform = {"inner": instrument_inner, "meter": instrument_meter, "caller": instrument_caller}[args.scope]
    args.output.write_text(transform(args.shard.read_text()))


if __name__ == "__main__":
    main()
