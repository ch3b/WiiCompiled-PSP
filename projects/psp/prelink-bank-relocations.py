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

args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_bytes(bank_data)
print(f"Prelinked resident targets: J26={counts[8]:,} HI16={counts[9]:,} LO16={counts[10]:,}; "
      f"dynamic relocations retained={sum(entry[3] for entry in directory) - sum(counts.values()):,}")
