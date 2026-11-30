#!/usr/bin/env python3
"""Trace the archive list in the generated GetResource body for PSP QA."""

import sys
from pathlib import Path


def instrument(source):
    start = '#line 1 "func_800841B0.cpp"\n'
    before, lookup = source.split(start)
    end = lookup.index("\n#line ")
    body, after = lookup[:end], lookup[end:]

    def replace(old, new):
        nonlocal body
        if body.count(old) != 1:
            raise ValueError(f"unexpected GetResource translation near {old.splitlines()[0]}")
        body = body.replace(old, new, 1)

    replace("    goto loc_800841B0;", """    const uint32_t accessor = r3;
    const uint32_t lookupCaller = ctx->lr;
    uint32_t originalFirst = 0;
    uint32_t originalNode = 0;
    uint32_t beforeCallSentinel = 0;
    goto loc_800841B0;""")
    replace("    r31 = MemoryInline::FlatRead32((r3 + 8));", """    r31 = MemoryInline::FlatRead32((r3 + 8));
    originalFirst = r31;""")
    replace("loc_800841DC:\n{", """loc_800841DC:
{
    originalNode = r31;
    beforeCallSentinel = r30;
    if (r31 == 0 || r30 != accessor + 8)
        LogBadArchiveLink(false, lookupCaller, accessor, originalFirst,
                          r31, r30, r28);""")
    replace("    cr = ctx->cr;\n    SetCRResident",
            """    if (r31 != originalNode || r30 != beforeCallSentinel)
        LogBadArchiveLink(true, lookupCaller, accessor, originalNode,
                          r31, r30, r28);
    cr = ctx->cr;
    SetCRResident""")
    replace("    const uint32_t lookupCaller = ctx->lr;",
            "    const uint32_t lookupCaller = ctx->lr;\n"
            "    const uint32_t requestedType = r4, requestedName = r5;")
    replace("    return;", """    if (requestedType == 0x74696d67u)
        LogBadTextureLookup(lookupCaller, accessor, requestedName, r3);
    return;""")
    source = before + start + body + after
    for address, event in (("80084070", 0), ("800840E0", 2), ("80084170", 3)):
        marker = f'#line 1 "func_{address}.cpp"\n'
        prefix, routine = source.split(marker)
        stop = routine.index("\n#line ")
        code, suffix = routine[:stop], routine[stop:]
        entry = f"    goto loc_{address};"
        if code.count(entry) != 1:
            raise ValueError(f"unexpected archive lifecycle entry {address}")
        code = code.replace(entry, f"""    const uint32_t object = r3;
    const uint32_t caller = ctx->lr;
    const uint32_t argument = r4;
    LogArchiveState({event}, caller, object, argument);
{entry}""", 1)
        if address != "800840E0":
            if code.count("    return;") != 1:
                raise ValueError(f"unexpected archive lifecycle exit {address}")
            code = code.replace("    return;", f"""    LogArchiveState({event + 1}, caller, object, argument);
    return;""", 1)
        source = prefix + marker + code + suffix
    # The declarations must precede the constructor and attach bodies.
    first_hook = '#line 1 "func_80084070.cpp"\n'
    return source.replace(first_hook, LOGGER + first_hook, 1)


LOGGER = """
#include <cstdio>
extern "C" int g_gxFrameCount;
namespace {
void __attribute__((noinline)) LogArchiveState(unsigned event, uint32_t caller, uint32_t object, uint32_t argument) {
    static unsigned records = 0;
    if (g_gxFrameCount < 540 || records >= 128 || object < 0x80000000u)
        return;
    ++records;
    constexpr const char* events[] = {"ctor_in", "ctor_out", "dtor", "attach_in", "attach_out"};
    uint32_t table = 0, count = 0, first = 0, tail = 0;
    Memory::TryRead32(object, table);
    Memory::TryRead32(object + 4, count);
    Memory::TryRead32(object + 8, first);
    Memory::TryRead32(object + 12, tail);
    char line[180];
    std::snprintf(line, sizeof(line),
                  "[psp archive lifecycle] %s lr=%08x object=%08x argument=%08x table=%08x count=%u first=%08x tail=%08x\\n",
                  events[event], caller, object, argument, table, count, first, tail);
    std::fputs(line, stderr);
}

void __attribute__((noinline)) LogBadTextureLookup(uint32_t caller, uint32_t accessor, uint32_t resource, uint32_t result) {
    static unsigned records = 0;
    if (g_gxFrameCount < 540 || records >= 32)
        return;
    uint32_t magic = 0;
    if (result >= 0x80000000u && Memory::TryRead32(result, magic) && magic == 0x0020af30u)
        return;
    ++records;
    const char* name = Memory::Contains(resource, 48)
        ? reinterpret_cast<const char*>(Memory::GetPointer(resource, 48)) : "";
    char line[160];
    std::snprintf(line, sizeof(line),
                  "[psp texture lookup] lr=%08x accessor=%08x result=%08x magic=%08x name=%.48s\\n",
                  caller, accessor, result, magic, name);
    std::fputs(line, stderr);
}

void __attribute__((noinline)) LogBadArchiveLink(bool afterLookup, uint32_t caller, uint32_t accessor,
                       uint32_t first, uint32_t node, uint32_t sentinel, uint32_t resource) {
    static unsigned lines = 0;
    if (lines++ >= 8) return;
    uint32_t count = 0, tail = 0, next = 0;
    Memory::TryRead32(accessor + 4, count);
    Memory::TryRead32(accessor + 12, tail);
    if (node >= 0x80000000u) Memory::TryRead32(node, next);
    const char* name = Memory::Contains(resource, 32)
        ? reinterpret_cast<const char*>(Memory::GetPointer(resource, 32)) : "";
    char line[240];
    std::snprintf(line, sizeof(line),
                  "[psp archive invariant] %s lr=%08x accessor=%08x first=%08x node=%08x sentinel=%08x tail=%08x count=%u next=%08x name=%.32s\\n",
                  afterLookup ? "after lookup" : "before lookup", caller, accessor, first, node, sentinel, tail, count, next, name);
    std::fputs(line, stderr);
}
}
"""


if __name__ == "__main__":
    source, output = map(Path, sys.argv[1:])
    output.write_text(instrument(source.read_text()))
