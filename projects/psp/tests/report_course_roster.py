#!/usr/bin/env python3
"""Report packed PSP roster coverage and texture residency for a full field."""

import argparse
from pathlib import Path
import struct


HEADER = struct.Struct("<8s5I4f")
TEXTURE = struct.Struct("<IHHHBB")
BATCH = struct.Struct("<4I4f")
ROAD_TEXTURE = 1 << 8
KART_BATCH = 1 << 4
EDRAM_BYTES = 2 * 1024 * 1024
SURFACE_BYTES = 3 * 512 * 272 * 2


def report(path, minimum_drivers):
    raw = path.read_bytes()
    version, size, texture_count, batch_count, triangles, variants, *_ = HEADER.unpack_from(raw)
    if (version != b"WCTRACK6" or size != len(raw) or size > 12 * 1024 * 1024
            or not 1 <= texture_count <= 128 or not 1 <= batch_count <= 4096):
        raise ValueError("invalid variant package header")
    batches_at = HEADER.size + texture_count * TEXTURE.size
    if not batches_at + batch_count * BATCH.size <= variants < len(raw):
        raise ValueError("invalid variant table offset")
    slots = raw[variants]
    pairs_at = variants + 1
    slots_at = pairs_at + 2 * slots
    if not slots or slots_at + batch_count > len(raw):
        raise ValueError("invalid variant table length")
    pairs = list(struct.iter_unpack("<BB", raw[pairs_at:slots_at]))
    if len(set(pairs)) != slots or any(driver >= 24 or vehicle >= 18 for driver, vehicle in pairs):
        raise ValueError("invalid or duplicate driver and vehicle pair")

    textures = list(TEXTURE.iter_unpack(raw[HEADER.size:batches_at]))
    batches = BATCH.iter_unpack(raw[batches_at:batches_at + batch_count * BATCH.size])
    used_textures, used_slots = set(), set()
    for slot, (_, _, _, material, *_) in zip(raw[slots_at:slots_at + batch_count], batches):
        tex = material & 0xffff
        if slot > slots or bool(slot) != bool((material >> 16) & KART_BATCH) or tex >= texture_count:
            raise ValueError("invalid batch binding")
        used_slots.add(slot)
        used_textures.add(tex)
    if used_slots != set(range(slots + 1)):
        raise ValueError("a roster slot or the course has no geometry")

    # Follow preview.cpp's road-first placement and earlier-index alias rule.
    processed = {}
    resident = fallback = 0
    budget = EDRAM_BYTES - SURFACE_BYTES
    for tex in sorted(used_textures, key=lambda i: (not bool(textures[i][3] & ROAD_TEXTURE), i)):
        offset, width, height, flags, _, _ = textures[tex]
        length = sum((width >> level) * (height >> level) * 2
                     for level in range(1 + ((flags >> 1) & 3)))
        if not length or offset + length > len(raw):
            raise ValueError("texture data is outside the package")
        identity = (offset, length)
        aliases = any(i < tex and prior == identity for i, prior in processed.items())
        processed[tex] = identity
        if aliases:
            continue
        if resident + length <= budget:
            resident += length
        else:
            fallback += length

    drivers = len({driver for driver, _ in pairs})
    print(f"{path.name}: {drivers} distinct drivers, {slots} pairs, {size:,} package bytes, "
          f"{texture_count} textures, {batch_count:,} batches, {triangles:,} packed triangles")
    print(f"All slots selected: {resident:,}/{budget:,} texture bytes in EDRAM, "
          f"{fallback:,} texture bytes in main memory")
    if drivers < minimum_drivers:
        raise ValueError(f"requires {minimum_drivers} distinct drivers, found {drivers}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--min-drivers", type=int, choices=range(1, 25), default=1,
                        metavar="1..24")
    args = parser.parse_args()
    try:
        report(args.package, args.min_drivers)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{error}\n")
