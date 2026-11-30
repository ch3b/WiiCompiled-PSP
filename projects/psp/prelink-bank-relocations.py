"""Bake resident-bank targets into the PSP bank file after final PRX linking."""
import argparse
from collections import Counter
from pathlib import Path
import struct

BANK_HEADER = struct.Struct("<4sIII")
BANK_ENTRY = struct.Struct("<IIIII")
RELOCATION = struct.Struct("<III")
MAP_HEADER = struct.Struct("<4sIIII")
MAP_ENTRY = struct.Struct("<II")

parser = argparse.ArgumentParser()
parser.add_argument("banks", type=Path, help="bank file produced from the layout ELF")
parser.add_argument("resident_map", type=Path, help="StaticR.map from the final resident PRX")
parser.add_argument("output", type=Path)
parser.add_argument("--compact-jumps", action="store_true", help="store prelinked J26 locations as one word each")
args = parser.parse_args()

bank_data = bytearray(args.banks.read_bytes())
if len(bank_data) < BANK_HEADER.size:
    parser.error("truncated PSP bank file")
magic, version, bank_count, directory_size = BANK_HEADER.unpack_from(bank_data)
if magic != b"MKWB" or version != 1 or directory_size != bank_count * BANK_ENTRY.size:
    parser.error("unsupported PSP bank file")
if len(bank_data) < BANK_HEADER.size + directory_size:
    parser.error("truncated PSP bank directory")

map_data = args.resident_map.read_bytes()
if len(map_data) < MAP_HEADER.size:
    parser.error("truncated resident map")
map_magic, map_version, entry_count, _, _ = MAP_HEADER.unpack_from(map_data)
if map_magic != b"MKWM" or map_version != 2 or len(map_data) != MAP_HEADER.size + entry_count * MAP_ENTRY.size:
    parser.error("unsupported resident map")
resolved = dict(MAP_ENTRY.iter_unpack(map_data[MAP_HEADER.size:]))
if len(resolved) != entry_count:
    parser.error("duplicate linked address in resident map")

counts = Counter()
directory = [BANK_ENTRY.unpack_from(bank_data, BANK_HEADER.size + i * BANK_ENTRY.size)
             for i in range(bank_count)]
for bank_address, bank_size, code_offset, record_count, record_offset in directory:
    if record_offset + record_count * RELOCATION.size > len(bank_data):
        parser.error("bank relocation records extend past end of file")
    for i in range(record_count):
        position = record_offset + i * RELOCATION.size
        offset, kind, target = RELOCATION.unpack_from(bank_data, position)
        if offset + 4 > bank_size or offset % 4:
            parser.error("relocation offset is outside its bank")
        prelinked_kind = 0
        if kind == 4:
            word, = struct.unpack_from("<I", bank_data, code_offset + offset)
            linked = (((bank_address + offset + 4) & 0xF0000000) |
                      ((word & 0x03FFFFFF) << 2))
            if not (bank_address <= linked < bank_address + bank_size) and linked in resolved:
                prelinked_kind = 8
                target = resolved[linked]
        elif kind in (5, 6) and target in resolved:
            prelinked_kind = 9 if kind == 5 else 10
            target = resolved[target]
        if prelinked_kind:
            RELOCATION.pack_into(bank_data, position, offset, prelinked_kind, target)
            counts[prelinked_kind] += 1

if args.compact_jumps:
    # Version 2 splits the directory's count field into a high 16-bit count
    # of compact J26 offsets and a low 16-bit count of ordinary records.
    # Prelinked J26 targets can live in the instruction's own 26-bit field.
    compact_data = bytearray(BANK_HEADER.pack(magic, 2, bank_count, directory_size))
    compact_data.extend(bytes(directory_size))
    offsets = struct.Struct("<I")
    for bank_index, (address, size, code_at, count, records_at) in enumerate(directory):
        code = bytearray(bank_data[code_at:code_at + size])
        jumps = bytearray()
        other = bytearray()
        patched = set()
        for item in range(count):
            at = records_at + item * RELOCATION.size
            offset, kind, target = RELOCATION.unpack_from(bank_data, at)
            if offset in patched:
                parser.error("compact relocation stream requires unique instruction locations")
            patched.add(offset)
            if kind == 8 and target % 4 == 0 and target >> 28 == 0:
                word, = offsets.unpack_from(code, offset)
                if word >> 26 not in (2, 3):
                    parser.error("invalid prelinked J26 instruction")
                offsets.pack_into(code, offset, (word & 0xfc000000) | (target >> 2))
                jumps.extend(offsets.pack(offset))
            else:
                other.extend(bank_data[at:at + RELOCATION.size])
        jump_count = len(jumps) // offsets.size
        other_count = len(other) // RELOCATION.size
        if jump_count > 0xffff or other_count > 0xffff:
            parser.error("too many relocations in one bank for the compact stream")
        output_at = len(compact_data)
        BANK_ENTRY.pack_into(compact_data, BANK_HEADER.size + bank_index * BANK_ENTRY.size,
                             address, size, output_at, jump_count << 16 | other_count, output_at + size)
        compact_data.extend(code)
        compact_data.extend(jumps)
        compact_data.extend(other)
    print(f"Compact bank file: {len(bank_data):,} → {len(compact_data):,} bytes")
    bank_data = compact_data

args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_bytes(bank_data)
print(f"Prelinked resident targets: J26={counts[8]:,} HI16={counts[9]:,} LO16={counts[10]:,}; "
      f"dynamic relocations retained={sum(entry[3] for entry in directory) - sum(counts.values()):,}")
