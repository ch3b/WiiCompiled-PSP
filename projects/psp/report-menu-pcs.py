#!/usr/bin/env python3
"""Summarize PSP debugger PC samples against the matching resident ELF."""

import argparse
from bisect import bisect_right
from collections import Counter
from pathlib import Path
import re
import subprocess

SOFT_FLOAT = re.compile(r"^__(?:\w*df[23]|extendsfdf2|truncdfsf2|\w+df[sd]\w*)$")


def category(name):
    if SOFT_FLOAT.fullmatch(name):
        return "software double"
    if any(part in name for part in ("Memory::Read", "Memory::Write", "FlatRead", "FlatWrite")):
        return "out-of-line memory"
    if any(part in name for part in ("BankCache::", "InvokeBankEntry", "BankEntryLease")):
        return "bank dispatch"
    if name.startswith(("GX", "PspGx", "PspGX", "PspGu")):
        return "GX"
    if name.startswith("func_"):
        return "translated"
    return "other resident"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path, help="rows of display counter, hex PC, and CPU tick")
    parser.add_argument("elf", type=Path, help="resident ELF matching the sampled EBOOT")
    parser.add_argument("--nm", default="psp-nm")
    parser.add_argument("--base", required=True, type=lambda value: int(value, 0),
                        help="resident relocation base (logged entry minus ELF module_start)")
    args = parser.parse_args()
    symbols = {}
    output = subprocess.check_output([args.nm, "-nSC", args.elf], text=True)
    for line in output.splitlines():
        fields = line.split(maxsplit=3)
        if len(fields) == 4 and fields[2] in ("T", "t", "W", "w"):
            start, size = (int(value, 16) for value in fields[:2])
            if size:
                symbols[start] = size, fields[3]
    starts = sorted(symbols)

    totals = Counter()
    functions = Counter()
    seen = set()
    duplicates = 0
    for line in args.samples.read_text().splitlines():
        _, pc, ticks = line.split()
        pc = int(pc, 16)
        key = (pc, int(ticks))
        if key in seen:
            duplicates += 1
            continue
        seen.add(key)
        if pc == 0x08000000:
            totals["emulator idle PC"] += 1
            continue
        relative = pc - args.base
        index = bisect_right(starts, relative) - 1
        if index < 0 or relative >= starts[index] + symbols[starts[index]][0]:
            totals["unmapped (includes banked code)"] += 1
            continue
        name = symbols[starts[index]][1]
        totals[category(name)] += 1
        functions[name] += 1

    if not seen:
        parser.error("no sample rows")
    print(f"{len(seen)} samples, {duplicates} duplicate PC/tick pairs excluded")
    for name, count in totals.most_common():
        print(f"{count:5} {count / len(seen):7.1%}  {name}")
    print("Top resident symbols:")
    for name, count in functions.most_common(15):
        print(f"{count:5}  {name}")


if __name__ == "__main__":
    main()
