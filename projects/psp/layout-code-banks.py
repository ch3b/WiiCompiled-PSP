"""Lay out candidate StaticR code banks while keeping native symbols and relocations."""
import argparse
from collections import Counter
from bisect import bisect_right
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("object", type=Path, help="Relocatable PSP translation object")
parser.add_argument("output", type=Path)
parser.add_argument("--bank-dol", action="store_true", help="Also bank the upper DOL code range")
parser.add_argument("--bank-size", type=lambda value: int(value, 0), default=0x10000)
parser.add_argument("--max-bank-bytes", type=lambda value: int(value, 0), default=0)
parser.add_argument("--split-dol-bank-at", type=lambda value: int(value, 0), action="append", default=[])
parser.add_argument("--split-rel-bank-at", type=lambda value: int(value, 0), action="append", default=[])
parser.add_argument("--linker-script", type=Path,
                    default=Path("build-psp/pspdev/psp/sdk/lib/linkfile.prx"))
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()

rel_start, rel_end = 0x805103B4, 0x8088F400
bank_width = args.bank_size
if bank_width <= 0:
    parser.error("bank size must be positive")
# The PAL DOL's translated text spans the early boot functions as well as the
# upper game code. Bank it all: the cache is initialized before the DOL entry
# point is invoked, and keeping only a small resident trampoline saves several
# MiB of the PSP's scarce user heap.
dol_start, dol_end = 0x80004000, 0x80240000
dol_splits = sorted(set(args.split_dol_bank_at))
if dol_splits and (not args.bank_dol or any(
    not dol_start < address < dol_end or (address - dol_start) % bank_width == 0
    for address in dol_splits
)):
    parser.error("DOL split points must lie inside a bank in the banked DOL range")
rel_splits = sorted(set(args.split_rel_bank_at))
if any(not rel_start < address < rel_end or (address - rel_start) % bank_width == 0
       for address in rel_splits):
    parser.error("REL split points must lie inside a bank in the StaticR text range")
rel_boundaries = sorted([*range(rel_start, rel_end, bank_width), *rel_splits])
dol_boundaries = sorted([*range(dol_start, dol_end, bank_width), *dol_splits])
function_section = re.compile(r"\.text\.(?:unlikely\.)?func_([0-9A-Fa-f]{8})(?:_\w+)?$")
table = subprocess.check_output([str(args.bin / "psp-size"), "-A", str(args.object)], text=True)
instruction_sections = []
function_sizes = Counter()
for line in table.splitlines():
    fields = line.split()
    if len(fields) != 3 or not (match := function_section.fullmatch(fields[0])):
        continue
    guest = int(match[1], 16)
    size = int(fields[1])
    instruction_sections.append((fields[0], guest, size))
    function_sizes[guest] += size

def cap_boundaries(boundaries, end):
    if not args.max_bank_bytes:
        return boundaries
    splits = list(boundaries)
    current = -1
    size = 0
    for guest, function_size in sorted(function_sizes.items()):
        if not boundaries[0] <= guest < end:
            continue
        bank = bisect_right(boundaries, guest) - 1
        if bank != current:
            current = bank
            size = 0
        if function_size > args.max_bank_bytes:
            parser.error(f"function at 0x{guest:08x} exceeds the bank byte limit")
        if size + function_size > args.max_bank_bytes:
            splits.append(guest)
            size = 0
        size += function_size
    return sorted(splits)

if args.max_bank_bytes < 0:
    parser.error("bank byte limit must be nonnegative")
rel_boundaries = cap_boundaries(rel_boundaries, rel_end)
if args.bank_dol:
    dol_boundaries = cap_boundaries(dol_boundaries, dol_end)
rel_bank_count = len(rel_boundaries)
if rel_bank_count + (len(dol_boundaries) if args.bank_dol else 0) > 256:
    parser.error("bank layout must produce at most 256 banks")
sections = {}
bank_sizes = Counter()
for section, guest, size in instruction_sections:
    if rel_start <= guest < rel_end:
        bank = bisect_right(rel_boundaries, guest) - 1
    elif args.bank_dol and dol_start <= guest < dol_end:
        bank = rel_bank_count + bisect_right(dol_boundaries, guest) - 1
    else:
        continue
    sections[section] = bank
    bank_sizes[bank] += size

if not sections:
    parser.error("no PAL StaticR.rel instruction sections found")

bank_indices = {bank: index for index, bank in enumerate(sorted(bank_sizes))}
args.output.mkdir(parents=True, exist_ok=True)
renames = args.output / "rename-sections.rsp"
renames.write_text("".join(
    f"--rename-section\n{section}=.mkw_bank_{bank_indices[bank]:02d}.{section.removeprefix('.text.')}\n"
    for section, bank in sections.items()
))
subprocess.run([
    str(args.bin / "psp-objcopy"), f"@{renames}",
    str(args.object), str(args.output / "game-translation.o")
], check=True)

script = []
for bank, size in sorted(bank_sizes.items()):
    index = bank_indices[bank]
    output = f".mkw_bank_{index:02d}"
    script.extend((f"  {output} : ALIGN(16)", "  {", f"    *({output}.*)", "  }"))
    guest = rel_boundaries[bank] if bank < rel_bank_count else \
        dol_boundaries[bank - rel_bank_count]
    print(f"Bank {index:02d}, guest 0x{guest:08X}, {size:,} instruction bytes")
layout = args.linker_script.read_text()
init_section = re.search(r"^  \.init\s+:", layout, re.MULTILINE)
if not init_section:
    parser.error("cannot find the PSP SDK .init section for bank placement")
offset = init_section.start()
(args.output / "banks.ld").write_text(layout[:offset] + "\n".join(script) + "\n" + layout[offset:])
(args.output / "mem2-mib.txt").write_text("12\n" if args.bank_dol else "6\n")
