"""Keep symbols referenced by files that are loaded outside the resident ELF."""
import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("elf", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()

readelf = str(args.bin / "psp-readelf")
sections = subprocess.check_output([readelf, "-SW", str(args.elf)], text=True)
ranges = {
    int(index): (int(address, 16), int(size, 16))
    for index, address, size in re.findall(
        r"\.mkw_bank_(\d+)\s+PROGBITS\s+(\w+)\s+\w+\s+(\w+)", sections)
}
if not ranges:
    parser.error("ELF contains no PSP code banks")

roots = set()
pattern = re.compile(r"Relocation section '\.rel\.mkw_bank_(\d+)'")
with subprocess.Popen([readelf, "-rW", str(args.elf)], stdout=subprocess.PIPE, text=True) as process:
    active = None
    for line in process.stdout:
        if line.startswith("Relocation section"):
            match = pattern.match(line)
            active = ranges[int(match[1])] if match else None
        elif active and "R_MIPS_" in line:
            _, _, _, value, symbol, *_ = line.split()
            base, size = active
            if not base <= int(value, 16) < base + size and not symbol.startswith("."):
                roots.add(symbol)
    if process.wait():
        parser.error("cannot read linked bank relocations")
args.output.write_text("".join(f"--undefined={name}\n" for name in sorted(roots)))
print(f"Kept {len(roots):,} resident relocation targets")
