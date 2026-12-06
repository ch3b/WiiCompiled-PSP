import struct
import sys
from pathlib import Path


def texture_levels(brres):
    for at in range(len(brres)):
        if brres[at:at + 4] != b"TEX0":
            continue
        size, version, _, data, name = struct.unpack_from(">5I", brres, at + 4)
        if version != 3 or brres[at + name:at + name + 13] != b"ef_dotRot20s\0":
            continue
        width, height, fmt, levels = struct.unpack_from(">HHII", brres, at + 28)
        if (width, height, fmt, levels) != (128, 128, 4, 3):
            raise ValueError("Unexpected source shell texture")
        cursor = at + data
        for level in range(levels):
            side = width >> level
            words = struct.unpack_from(f">{side * side}H", brres, cursor)
            cursor += side * side * 2
            native = [0] * (side * side)
            source = iter(words)
            for ty in range(0, side, 4):
                for tx in range(0, side, 4):
                    for y in range(ty, ty + 4):
                        for x in range(tx, tx + 4):
                            rgb = next(source)
                            native[y * side + x] = ((rgb & 31) << 11) | (rgb & 0x7e0) | (rgb >> 11)
            edges = [*range(side), *range(side - 1, -1, -1)]
            yield struct.pack(f"<{side * side * 4}H", *(native[y * side + x] for y in edges for x in edges))
        if cursor != at + size:
            raise ValueError("Unexpected source mip span")
        return
    raise ValueError("Missing ef_dotRot20s")


def main():
    source, old_bank, destination = map(Path, sys.argv[1:])
    bank = bytearray(old_bank.read_bytes())
    if bank[:8] != b"WCBOXLO1":
        raise ValueError("Unexpected distant bank")
    table, = struct.unpack_from("<I", bank, 20)
    row = table + 12
    width, height, offset = struct.unpack_from("<3I", bank, row)
    if (width, height) != (256, 256):
        raise ValueError("Unexpected old shell dimensions")
    levels = list(texture_levels(source.read_bytes()))
    base = levels[0]
    old_words = struct.iter_unpack("<H", bank[offset:offset + len(base)])
    new_words = struct.iter_unpack("<H", base)
    changed_green = 0
    for (old,), (native,) in zip(old_words, new_words, strict=True):
        if old != (0x8000 | (native & 31) | (((native >> 6) & 31) << 5) | ((native >> 11) << 10)):
            raise ValueError("Existing bank disagrees with source RGB555")
        changed_green += bool(native & 0x20)
    bank[offset:offset + len(base)] = base
    bank.extend(bytes(-len(bank) % 16))
    struct.pack_into("<I", bank, 24, len(bank))
    bank.extend(b"".join(levels[1:]))
    bank[:8] = b"WCBOXLO2"
    struct.pack_into("<I", bank, 8, len(bank))
    destination.write_bytes(bank)
    print(f"All 65536 mirrored base texels match at RGB555 precision; {changed_green} restore an authored green bit.")
    print(f"Original three mip levels preserved. Package delta: {len(bank)-old_bank.stat().st_size} bytes.")


if __name__ == "__main__":
    main()
