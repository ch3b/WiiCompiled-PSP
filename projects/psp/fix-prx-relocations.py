#!/usr/bin/env python3
"""Hide an orphan, all-zero relocation section emitted by psp-prxgen."""

import struct
import sys
from pathlib import Path


def fix_prx(data):
    if len(data) < 52 or data[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("expected little-endian ELF32 PRX")
    kind, machine = struct.unpack_from("<HH", data, 16)
    if (kind, machine) != (0xFFA0, 8):
        raise ValueError("expected a MIPS PRX")
    table = struct.unpack_from("<I", data, 32)[0]
    entry_size, count, name_index = struct.unpack_from("<HHH", data, 46)
    if entry_size != 40 or not 0 < name_index < count or table + count * entry_size > len(data):
        raise ValueError("invalid PRX section table")

    def section(index):
        return struct.unpack_from("<10I", data, table + index * entry_size)

    names = section(name_index)
    name_offset, name_size = names[4:6]
    if name_offset + name_size > len(data):
        raise ValueError("invalid PRX section names")
    strings = data[name_offset:name_offset + name_size]
    for index in range(1, count):
        name, kind, flags, address, offset, size, link, info, _, entsize = section(index)
        if strings[name:name + 9] != b".rel.dyn\0":
            continue
        if (kind, flags, address, link, info, entsize) != (0x700000A0, 2, 0, 0, 0, 8):
            continue
        if not size or size % entsize or offset + size > len(data) or any(data[offset:offset + size]):
            continue
        # Preserve the layout and the payload. PRX loaders ignore PROGBITS
        # with no allocation flag when scanning for relocation sections.
        struct.pack_into("<II", data, table + index * entry_size + 4, 1, 0)
        return True
    return False


if __name__ == "__main__":
    path = Path(sys.argv[1])
    data = bytearray(path.read_bytes())
    if fix_prx(data):
        path.write_bytes(data)
        print("Reclassified orphan all-zero PRX relocation section")
