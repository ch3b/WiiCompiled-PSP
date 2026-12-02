"""Index already-cooked PSP geometry so identical ranges can share RAM."""

import argparse
import hashlib
from pathlib import Path
import struct
import tempfile

COURSE = struct.Struct("<8s5I4f")
TEXTURE = struct.Struct("<IHHHBB")
BATCH = struct.Struct("<4I4f")
BANK = struct.Struct("<8sI")
BANK_ENTRY = struct.Struct("<BBHII")
INDEX = struct.Struct("<8s4I")
PART = struct.Struct("<BBHIII")
RANGE = struct.Struct("<III")


def index_roster(course, bank):
    sources = (course, bank)
    ranges = []
    parts = []
    by_digest = {}

    def intern(blob, source, base, offset, length, data_at):
        if not length or offset % 16 or offset < data_at or offset + length > len(blob):
            raise ValueError("invalid range in cooked course or model")
        data = blob[offset:offset + length]
        key = hashlib.sha256(data).digest(), length
        candidates = by_digest.setdefault(key, [])
        for index in candidates:
            other, start, _ = ranges[index]
            if sources[other][start:start + length] == data:
                return index
        index = len(ranges)
        ranges.append((source, offset + base, length))
        candidates.append(index)
        return index

    def add_part(source, base, size, driver, vehicle):
        blob = memoryview(sources[source])[base:base + size]
        if size != len(blob) or size < COURSE.size:
            raise ValueError("truncated course or model")
        magic, length, textures, batches, _, reserved, *_ = COURSE.unpack_from(blob)
        textures_at = COURSE.size
        batches_at = textures_at + textures * TEXTURE.size
        data_at = (batches_at + batches * BATCH.size + 15) & ~15
        if (magic != b"WCTRACK5" or length != size or reserved or
                not 0 < textures <= 128 or not 0 < batches <= 4096 or data_at >= size):
            raise ValueError("invalid cooked course or model")
        def chunk(offset, length):
            return intern(blob, source, base, offset, length, data_at)

        table = bytearray(blob[:batches_at + batches * BATCH.size])
        for i in range(textures):
            at = textures_at + i * TEXTURE.size
            offset, width, height, flags, _, _ = TEXTURE.unpack_from(blob, at)
            levels = 1 + ((flags >> 1) & 3)
            if min(width, height) >> (levels - 1) < 8 or max(width, height) > 512:
                raise ValueError("invalid texture dimensions")
            texels = sum((width >> level) * (height >> level) for level in range(levels))
            struct.pack_into("<I", table, at, chunk(offset, texels * 2))
        for i in range(batches):
            at = batches_at + i * BATCH.size
            vertices, indices, count, material, *_ = BATCH.unpack_from(blob, at)
            if not 0 < count <= 65535 or count % 3 or (material & 0xffff) >= textures:
                raise ValueError("invalid batch")
            elements = blob[indices:indices + 2 * count]
            if len(elements) != 2 * count:
                raise ValueError("truncated index list")
            vertex_count = 1 + max(element for element, in struct.iter_unpack("<H", elements))
            struct.pack_into("<2I", table, at, chunk(vertices, 24 * vertex_count), chunk(indices, 2 * count))
        parts.append((driver, vehicle, table))

    if len(bank) < BANK.size:
        raise ValueError("truncated model bank")
    magic, count = BANK.unpack_from(bank)
    next_at = BANK.size + count * BANK_ENTRY.size
    if magic != b"WCKART01" or not 0 < count <= 288 or next_at >= len(bank):
        raise ValueError("invalid model bank header")
    add_part(0, 0, len(course), 255, 255)
    seen = set()
    for i in range(count):
        driver, vehicle, reserved, base, size = BANK_ENTRY.unpack_from(bank, BANK.size + i * BANK_ENTRY.size)
        if driver >= 24 or vehicle >= 36 or reserved or (driver, vehicle) in seen or base != next_at:
            raise ValueError("invalid model bank entry")
        add_part(1, base, size, driver, vehicle)
        seen.add((driver, vehicle))
        next_at += size
    if next_at != len(bank) or not 0 < len(ranges) <= 8192:
        raise ValueError("invalid bank extent or range count")

    ranges_at = INDEX.size + PART.size * len(parts)
    tables_at = ranges_at + RANGE.size * len(ranges)
    output = bytearray(INDEX.pack(b"WCFIELD1", len(parts), len(ranges), ranges_at, tables_at))
    position = tables_at
    for driver, vehicle, table in parts:
        output.extend(PART.pack(driver, vehicle, 0, position, len(table), 0))
        position += len(table)
    for row in ranges:
        output.extend(RANGE.pack(*row))
    for _, _, table in parts:
        output.extend(table)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("bank", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    temporary = None
    try:
        payload = index_roster(args.course.read_bytes(), args.bank.read_bytes())
        with tempfile.NamedTemporaryFile(dir=args.output.parent, prefix=args.output.name + ".",
                                         suffix=".tmp", delete=False) as file:
            temporary = Path(file.name)
            file.write(payload)
        temporary.replace(args.output)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
