"""Cook the original collision prisms into metre-scale triangles and a PSP grid."""

import argparse
from collections import defaultdict
from pathlib import Path
import struct
import runpy

import numpy as np

extract = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                             "native-menu" / "pack-cup-page.py"))["extract"]
SCALE = 0.01

CELL = 16
FLOOR = {*range(10), 0x0b, 0x13, 0x15, 0x16, 0x17, 0x1d}
WALL = {0x0c, 0x0d, 0x0f, 0x14, 0x1e, 0x1f}


def pack_driving(common):
    data = extract(common)
    def entry(name, index):
        blob = data[name]
        count, = struct.unpack_from(">I", blob)
        if len(blob) != 4 + count * 0x18c or index >= count:
            raise ValueError(f"unsupported {name} table")
        return blob[4 + index * 0x18c:4 + (index + 1) * 0x18c]

    kart = entry("kartParam.bin", 1)   # Standard Kart M
    driver = entry("driverParam.bin", 7)  # Luigi
    offsets = (*range(0x18, 0x6c, 4), *range(0x70, 0xf0, 4), *range(0xf0, 0x170, 4))
    stats = [struct.unpack_from(">f", kart, offset)[0] +
             struct.unpack_from(">f", driver, offset)[0] for offset in offsets]
    mini_turbo = sum(struct.unpack_from(">I", record, 0x6c)[0]
                     for record in (kart, driver))
    camera = struct.unpack_from(">4f", data["kartCameraParam.bin"], 5 * 16)
    return struct.pack(f"<{len(stats)}fI4f", *stats, mini_turbo, *camera)


def cook(archive, output, common):
    data = extract(archive)["course.kcl"]
    pos_at, normal_at, prism_at, end = struct.unpack_from(">4I", data)
    positions = np.frombuffer(data[pos_at:normal_at], dtype=">f4").reshape(-1, 3)
    normals = np.frombuffer(data[normal_at:prism_at + 16], dtype=">f4").reshape(-1, 3)
    grid = defaultdict(list)
    triangles = bytearray()
    for length, pos, normal, edge_a, edge_b, edge_c, flags in struct.iter_unpack(
            ">f6H", data[prism_at + 16:end]):
        surface = flags & 31
        if surface not in FLOOR and surface not in WALL:
            continue
        a = positions[pos]
        n = normals[normal]
        if surface in FLOOR and n[1] <= 0.25:
            continue
        cross_a = np.cross(normals[edge_a], n)
        cross_b = np.cross(normals[edge_b], n)
        dot_a = np.dot(cross_a, normals[edge_c])
        dot_b = np.dot(cross_b, normals[edge_c])
        if min(abs(dot_a), abs(dot_b)) < 1e-6:
            continue
        points = np.array((a, a + cross_b * (length / dot_b),
                           a + cross_a * (length / dot_a))) * SCALE
        low = np.floor((points.min(axis=0)[[0, 2]] - 1.5) / CELL).astype(int)
        high = np.floor((points.max(axis=0)[[0, 2]] + 1.5) / CELL).astype(int)
        index = len(triangles) // 52
        triangles += struct.pack("<12fI", *points.flatten(), *n, surface)
        for z in range(low[1], high[1] + 1):
            for x in range(low[0], high[0] + 1):
                grid[x, z].append(index)

    min_x = min(x for x, _ in grid)
    min_z = min(z for _, z in grid)
    width = max(x for x, _ in grid) + 1 - min_x
    depth = max(z for _, z in grid) + 1 - min_z
    offsets = [0]
    indices = []
    for z in range(min_z, min_z + depth):
        for x in range(min_x, min_x + width):
            indices.extend(grid.get((x, z), ()))
            offsets.append(len(indices))
    with output.open("wb") as file:
        file.write(struct.pack("<8s2i4I", b"WCCOLL02", min_x, min_z, width, depth,
                               len(triangles) // 52, len(indices)))
        file.write(pack_driving(common))
        file.write(triangles)
        file.write(struct.pack(f"<{len(offsets)}I", *offsets))
        file.write(struct.pack(f"<{len(indices)}H", *indices))
    print(f"Collision: {len(triangles) // 52} triangles, {width}x{depth} grid, {len(indices)} references")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("common", type=Path)
    args = parser.parse_args()
    cook(args.course, args.output, args.common)
