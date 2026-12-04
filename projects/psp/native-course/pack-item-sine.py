"""Extract ObjThrowable's authored sine lookup from the supplied main.dol."""
from pathlib import Path
import struct
import sys

source, output = map(Path, sys.argv[1:])
dol = source.read_bytes()
offsets = struct.unpack_from(">18I", dol, 0)
addresses = struct.unpack_from(">18I", dol, 0x48)
sizes = struct.unpack_from(">18I", dol, 0x90)
table, length = 0x80248010, 4096

for offset, address, size in zip(offsets, addresses, sizes):
    if address <= table and table + length <= address + size:
        start = offset + table - address
        data = dol[start:start + length]
        if len(data) != length:
            raise ValueError("Truncated item sine table")
        output.write_bytes(data)
        break
else:
    raise ValueError("Item sine table is missing from the supplied DOL")
