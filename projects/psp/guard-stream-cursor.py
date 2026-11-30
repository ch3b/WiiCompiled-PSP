#!/usr/bin/env python3
"""Keep an out-of-range AX cursor from trapping the PSP stream callback."""

import sys
from pathlib import Path


def guard(source):
    marker = '#line 1 "func_800A7410.cpp"\n'
    before, routine = source.split(marker)
    end = routine.index("\n#line ")
    body, after = routine[:end], routine[end:]
    original = """    r0 = MemoryInline::FlatRead32((r31 + 260));
    r28 = PPC_Divwu(static_cast<uint32_t>(r3), static_cast<uint32_t>(r0));
    goto loc_800A7578;"""
    if body.count(original) != 1:
        raise ValueError("unexpected stream cursor translation")
    replacement = """    r0 = MemoryInline::FlatRead32((r31 + 260));
    {
        const uint32_t voice = r28;
        r28 = PPC_Divwu(static_cast<uint32_t>(r3), static_cast<uint32_t>(r0));
        // UpdatePlayingBlockIndex advances within the current set of buffers,
        // then resets to zero and switches to the regular set on wrap.
        const uint32_t active = MemoryInline::FlatRead32(r31 + 336);
        const uint32_t regular = MemoryInline::FlatRead32(r31 + 324);
        const uint32_t current = MemoryInline::FlatRead32(r31 + 340);
        const bool canReach = r28 == current || r28 < regular ||
                              (r28 >= current && r28 < active);
        if (r0 == 0 || !canReach) {
            PspReportStreamCursor(r3, r0, r28, active, regular, current, voice);
            goto loc_800A7584;
        }
    }
    goto loc_800A7578;"""
    return before + LOGGER + marker + body.replace(original, replacement) + after


def normalize_ax(source):
    marker = '#line 1 "func_8008A390.cpp"\n'
    before, routine = source.split(marker)
    end = routine.index("\n#line ")
    body, after = routine[:end], routine[end:]
    byte_address = "    r4 = (r4 + -2147483648);"
    sample_address = "    r3 = (r3 + r0);"
    if body.count(byte_address) != 2 or body.count(sample_address) != 2:
        raise ValueError("unexpected AX playing sample translation")
    # PSP AX mixes from either physical or virtual game memory aliases.
    # Convert both to the DSP address space before deriving a sample index.
    # The DSP read cursor can come from either the PB snapshot or writeback.
    body = body.replace(byte_address, "    r4 &= 0x3fffffffu;")
    body = body.replace(sample_address, "    r3 = (r3 + r0) & 0x3fffffffu;")
    return before + marker + body + after


LOGGER = r"""
#include <cstdio>
extern "C" __attribute__((noinline, noclone))
void PspReportStreamCursor(uint32_t sample, uint32_t blockSamples, uint32_t target,
                           uint32_t active, uint32_t regular, uint32_t current,
                           uint32_t voice) {
    static unsigned reports = 0;
    if (reports >= 4)
        return;
    ++reports;
    uint32_t axVoice = 0, pb = 0, base = 0, format = 0;
    if (Memory::Contains(voice, 16))
        Memory::TryRead32(voice + 12, axVoice);
    if (axVoice && Memory::Contains(axVoice, 24)) {
        Memory::TryRead32(axVoice, pb);
        Memory::TryRead32(axVoice + 16, base);
        Memory::TryRead32(axVoice + 20, format);
    }
    uint32_t cursor = 0, next = 0;
    if (pb && Memory::Contains(pb, 166)) {
        Memory::TryRead32(pb + 158, cursor);
        Memory::TryRead32(pb + 162, next);
    }
    char line[224];
    std::snprintf(line, sizeof(line),
                 "[psp stream cursor] ignoring sample=%u block_samples=%u "
                 "target=%u active=%u regular=%u current=%u base=%08x format=%u "
                 "pb_cursor=%08x pb_next=%08x\n",
                 sample, blockSamples, target, active, regular, current, base, format,
                 cursor, next);
    std::fputs(line, stderr);
}
"""


if __name__ == "__main__":
    args = sys.argv[1:]
    transform = guard
    if args[:1] == ["--normalize-ax"]:
        transform = normalize_ax
        args = args[1:]
    source, output = map(Path, args)
    output.write_text(transform(source.read_text()))
