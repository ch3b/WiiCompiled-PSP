"""Pack a closed PSP waypoint route from selected course path groups."""

import argparse
import math
from pathlib import Path
import runpy
import struct


def pack_route(course, output, groups):
    cooker = runpy.run_path(str(Path(__file__).with_name("pack-course.py")))
    kmp = cooker["EXTRACT"](course)["course.kmp"]
    point_count, points_at = cooker["kmp_section"](kmp, b"ENPT")
    group_count, groups_at = cooker["kmp_section"](kmp, b"ENPH")
    points = []
    for current, following in zip(groups, groups[1:] + groups[:1]):
        if not 0 <= current < group_count:
            raise ValueError(f"invalid path group {current}")
        entry = kmp[groups_at + 16 * current:groups_at + 16 * (current + 1)]
        start, count = entry[:2]
        if following not in entry[8:14] or start + count > point_count:
            raise ValueError(f"invalid link from path group {current} to {following}")
        for index in range(start, start + count):
            x, _, z = struct.unpack_from(">3f", kmp, points_at + 20 * index)
            points.append((x * cooker["SCALE"], z * cooker["SCALE"]))
    # The PSP route reader bounds segment length at 100 metres. Keep each
    # authored point and split longer edges without changing the traced line.
    bounded = []
    for (x, z), (next_x, next_z) in zip(points, points[1:] + points[:1]):
        span = math.hypot(next_x - x, next_z - z)
        if not math.isfinite(span) or span < 1:
            raise ValueError("invalid course route segment")
        count = math.ceil(span / 99)
        if len(bounded) + count > 128:
            raise ValueError("course route exceeds 128 PSP waypoints")
        bounded.append((x, z))
        for i in range(1, count):
            t = i / count
            bounded.append((x + t * (next_x - x), z + t * (next_z - z)))
    points = bounded
    if len(points) < 3:
        raise ValueError(f"unsupported route length {len(points)}")
    output.write_bytes(struct.pack("<I", len(points)) +
                       b"".join(struct.pack("<2f", *point) for point in points))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("groups", type=int, nargs="+")
    args = parser.parse_args()
    pack_route(args.course, args.output, args.groups)
