#!/usr/bin/env python3
"""Add bounded hardware trace points to the translated startup return."""

import argparse
from pathlib import Path

FUNCTION = '#line 1 "func_802435DC.cpp"'
NEXT = '#line 1 "func_802436E0.cpp"'


def instrument(source):
    if source.count(FUNCTION) != 1 or source.count(NEXT) != 1:
        raise ValueError("expected uniquely identified startup functions")
    start = source.index(FUNCTION)
    finish = source.index(NEXT, start)
    body = source[start:finish]
    marker = 'loc_802436C4:\n{\n'
    if body.count(marker) != 1:
        raise ValueError("expected the original 802436C4 epilogue")
    call = '    InvokeIndirectCpu(ctr, ctx);\n'
    after_lr = body.index('    ctx->lr = 0x802436C4u;')
    position = body.index(call, after_lr) + len(call)
    body = body[:position] + (
        '    PspTraceBootEpilogue("virtual return", ctx->gpr[1], ctx->lr);\n'
    ) + body[position:]
    for reg, offset in (("r0", 36), ("r31", 28), ("r30", 24), ("r29", 20)):
        line = f'    {reg} = MemoryInline::FlatRead32((r1 + {offset}));\n'
        start = body.index(marker)
        if body[start:].count(line) != 1:
            raise ValueError(f"expected one saved {reg} read")
        body = body[:start] + body[start:].replace(
            line,
            f'    PspTraceBootEpilogue("read {reg}", (r1 + {offset}), 0);\n'
            + line
            + f'    PspTraceBootEpilogue("read {reg} done", (r1 + {offset}), {reg});\n',
            1,
        )
    epilogue = body.index(marker)
    ret = body.index('    return;', epilogue)
    body = body[:ret] + '    PspTraceBootEpilogue("native return", r1, r0);\n' + body[ret:]
    declaration = 'extern "C" void PspTraceBootEpilogue(const char*, uint32_t, uint32_t) noexcept;\n'
    start = source.index(FUNCTION)
    return source[:start] + declaration + body + source[finish:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shard", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_text(instrument(args.shard.read_text()))


if __name__ == "__main__":
    main()
