"""Measure linked PSP code and estimate the static startup dependency set."""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("object", type=Path)
parser.add_argument("--bank-size", type=lambda x: int(x, 0), default=0x40000,
                    help="Width of a candidate code bank in guest address space")
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()
if args.bank_size <= 0:
    parser.error("--bank-size must be positive")

# Linked PAL StaticR.rel executable range used by the PSP game loader.
rel_start, rel_end = 0x805103B4, 0x8088F400
function_name = re.compile(r"(?:\.text\.(?:unlikely\.)?)?func_([0-9A-Fa-f]{8})(?:_\w+)?$")

def bank(symbol):
    match = function_name.fullmatch(symbol)
    if not match:
        return None
    address = int(match[1], 16)
    if rel_start <= address < rel_end:
        return rel_start + ((address - rel_start) // args.bank_size) * args.bank_size
    return 0


def lines(tool, *flags):
    with subprocess.Popen(
        [str(args.bin / f"psp-{tool}"), *flags, str(args.object)],
        stdout=subprocess.PIPE, text=True
    ) as process:
        yield from process.stdout
        if process.wait():
            raise SystemExit(f"psp-{tool} failed")

sizes = {}
totals = Counter()
bank_sizes = Counter()
for line in lines("size", "-A"):
    fields = line.split()
    if len(fields) != 3 or not fields[1].isdigit():
        continue
    section, size, _ = fields
    if section == ".text" or section.startswith(".text."):
        size = int(size)
        totals["Instructions"] += size
        if "statefree" in section:
            totals["State-free specializations"] += size
        sizes[section] = size
        region = bank(section)
        if region is not None:
            bank_sizes[region] += size

edges = defaultdict(set)
source = None
source_bank = None
bank_calls = Counter()
address_references = defaultdict(set)
for line in lines("readelf", "-rW"):
    if line.startswith("Relocation section"):
        match = re.match(r"Relocation section '\.rela?(\.text\.[^']+)'", line)
        source = match[1] if match else None
        source_bank = bank(source) if source else None
    else:
        fields = line.split()
        if len(fields) >= 5 and fields[2].startswith("R_MIPS_"):
            symbol = fields[4]
            destination = bank(symbol)
            if destination:
                if fields[2] == "R_MIPS_26" and source_bank != destination:
                    bank_calls[source_bank, destination] += 1
                if fields[2] == "R_MIPS_32" and source_bank != destination:
                    address_references[destination].add(symbol)
            if source:
                for section in (symbol, f".text.{symbol}", f".text.unlikely.{symbol}"):
                    if section in sizes:
                        edges[source].add(section)

entry = ".text.func_800060A4"
if entry not in sizes:
    raise SystemExit(f"Missing startup section: {entry}")
pending = [entry]
visited = set()
while pending:
    section = pending.pop()
    if section not in visited:
        visited.add(section)
        pending.extend(edges[section] - visited)

for label, size in totals.items():
    print(f"{label}: {size / 2**20:.2f} MiB")
print(f"Startup static references: {len(visited)} sections, "
      f"{sum(sizes[s] for s in visited) / 2**20:.2f} MiB")
print("Static references include untaken branches and omit indirect dispatch and runtime callbacks.")

print("PAL StaticR.rel bank candidates:")
for region, size in sorted(bank_sizes.items()):
    if not region:
        continue
    resident_calls = bank_calls[0, region] + bank_calls[None, region]
    other_bank_calls = sum(count for (origin, destination), count in bank_calls.items()
                           if destination == region and origin)
    print(f"  0x{region:08X}: {size / 2**20:.2f} MiB, "
          f"{resident_calls} direct transfers from resident code, "
          f"{other_bank_calls} from other banks, "
          f"{len(address_references[region])} distinct address-relocation targets")
print("Relocations measure static references. Runtime call frequency and bank residency remain unmeasured.")
