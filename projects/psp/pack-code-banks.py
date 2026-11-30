"""Export linked PSP code bank bytes and their MIPS relocations."""
import argparse
from pathlib import Path
import re
import struct
import subprocess

HEADER = struct.Struct("<4sIII")
BANK = struct.Struct("<IIIII")
RELOCATION = struct.Struct("<III")
RELOCATION_TYPES = {"R_MIPS_26": 4, "R_MIPS_HI16": 5, "R_MIPS_LO16": 6, "R_MIPS_GPREL16": 7}

parser = argparse.ArgumentParser()
parser.add_argument("elf", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--bin", type=Path, default=Path("build-psp/pspdev/bin"))
args = parser.parse_args()
readelf = str(args.bin / "psp-readelf")
symbols = subprocess.check_output([str(args.bin / "psp-nm"), str(args.elf)], text=True)
gp_match = re.search(r"^(\w+) [A-Za-z] _gp$", symbols, re.MULTILINE)
if not gp_match:
    parser.error("linked ELF has no global pointer symbol")
global_pointer = int(gp_match[1], 16)
sections = subprocess.check_output([readelf, "-SW", str(args.elf)], text=True)
banks = {}
section_pattern = re.compile(
    r"\[\s*\d+\]\s+\.mkw_bank_(\d+)\s+PROGBITS\s+(\w+)\s+(\w+)\s+(\w+)")
for line in sections.splitlines():
    match = section_pattern.search(line)
    if match:
        index = int(match[1])
        address, offset, size = (int(value, 16) for value in match.groups()[1:])
        banks[index] = (address, offset, size, [])

if not banks or sorted(banks) != list(range(len(banks))):
    parser.error("expected consecutive executable banks in the linked PSP ELF")

relocation_section = re.compile(r"Relocation section '\.rel\.mkw_bank_(\d+)'")
with subprocess.Popen([readelf, "-rW", str(args.elf)], stdout=subprocess.PIPE, text=True) as process:
    bank = None
    for line in process.stdout:
        if line.startswith("Relocation section"):
            match = relocation_section.match(line)
            bank = banks[int(match[1])] if match else None
        elif bank and "R_MIPS_" in line:
            fields = line.split()
            address, _, kind, target = fields[:4]
            if kind not in RELOCATION_TYPES:
                parser.error(f"unsupported relocation in code bank: {kind}")
            base, _, size, records = bank
            offset = int(address, 16) - base
            if offset < 0 or offset + 4 > size or offset % 4:
                parser.error(f"relocation outside code bank at {address}")
            records.append((offset, RELOCATION_TYPES[kind], int(target, 16)))
    if process.wait():
        parser.error("psp-readelf failed to read relocations")

directory_size = len(banks) * BANK.size
payload_offset = HEADER.size + directory_size
entries = []
for index, (address, _, size, records) in sorted(banks.items()):
    entries.append((address, size, payload_offset, len(records), payload_offset + size))
    payload_offset += size + len(records) * RELOCATION.size

with args.elf.open("rb") as source, args.output.open("wb") as output:
    output.write(HEADER.pack(b"MKWB", 1, len(banks), directory_size))
    for entry in entries:
        output.write(BANK.pack(*entry))
    for index, (base, file_offset, size, records) in sorted(banks.items()):
        source.seek(file_offset)
        instructions = source.read(size)
        if len(instructions) != size:
            parser.error("truncated instruction section")
        # ELF32/MIPS uses REL, so a HI16 addend is completed by the matching
        # LO16 instruction. Store each relocation's effective linked address;
        # the PSP runtime map then redirects that exact address to resident
        # data/code, including section-symbol offsets.
        pending_hi = {}
        paired_lo = {}
        for record_index, (offset, kind, symbol) in enumerate(records):
            if kind == 5:
                pending_hi.setdefault(symbol, []).append(record_index)
            elif kind == 6:
                lo_word, = struct.unpack_from("<I", instructions, offset)
                lo = lo_word & 0xFFFF
                signed_lo = lo - 0x10000 if lo & 0x8000 else lo
                highs = pending_hi.pop(symbol, [])
                effective = []
                for high_index in highs:
                    high_offset, _, _ = records[high_index]
                    hi_word, = struct.unpack_from("<I", instructions, high_offset)
                    linked = ((hi_word & 0xFFFF) << 16) + signed_lo
                    records[high_index] = (high_offset, 5, linked & 0xFFFFFFFF)
                    effective.append(linked & 0xFFFFFFFF)
                # A compiler can keep the high half in a register and use it
                # for multiple loads and stores. The LO immediate in a linked
                # ELF is already the low half of the effective address.
                key = (symbol, lo)
                if effective:
                    linked = effective[-1]
                    paired_lo[key] = linked
                else:
                    linked = paired_lo.get(key, ((symbol + 0x8000) & ~0xFFFF) + signed_lo)
                records[record_index] = (offset, 6, linked & 0xFFFFFFFF)
        if pending_hi:
            parser.error(f"unpaired HI16 relocation in bank {index}")
        output.write(instructions)
        for offset, kind, symbol in records:
            if kind == 7:
                displacement, = struct.unpack_from("<h", instructions, offset)
                symbol = global_pointer + displacement
            output.write(RELOCATION.pack(offset, kind, symbol))

print(f"Packed {len(banks)} banks, {sum(e[1] for e in entries):,} instruction bytes, "
      f"{sum(e[3] for e in entries):,} relocations")
