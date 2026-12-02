"""Cook compact, uncompressed U8 archives for native Luigi Circuit physics."""

import argparse
from pathlib import Path
import runpy
import struct

NODE = struct.Struct(">3I")


def pack_u8(files):
    tree = {}
    for path, payload in sorted(files.items()):
        *folders, name = path.split("/")
        folder = tree
        for part in folders:
            folder = folder.setdefault(part, {})
        folder[name] = payload

    names = bytearray()
    nodes = []

    def add(name, value, parent):
        index = len(nodes)
        offset = len(names)
        names.extend(name.encode("ascii") + b"\0")
        nodes.append(None)
        if isinstance(value, dict):
            for child, entry in value.items():
                add(child, entry, index)
            nodes[index] = (0x01000000 | offset, parent, len(nodes), None)
        else:
            nodes[index] = (offset, 0, len(value), value)

    add("", tree, 0)
    root = 32
    header_bytes = len(nodes) * NODE.size + len(names)
    first_data = (root + header_bytes + 31) & ~31
    result = bytearray(first_data)
    struct.pack_into(">4I", result, 0, 0x55AA382D, root, header_bytes, first_data)
    names_start = root + len(nodes) * NODE.size
    result[names_start:names_start + len(names)] = names
    for index, (tag, start, size, payload) in enumerate(nodes):
        if payload is not None:
            result.extend(bytes(-len(result) % 32))
            start = len(result)
            result.extend(payload)
        NODE.pack_into(result, root + index * NODE.size, tag, start, size)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("course", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    extract = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                 "native-menu" / "pack-cup-page.py"))["extract"]
    common = {name: data for name, data in extract(args.common).items()
              if name.endswith((".bin", ".bsp")) or name == "driver.brres"}
    # Keep authored per-object resources in case a physics object reads them.
    # The host cooker handles the three scenery-only models separately.
    scenery = {"course_model.brres", "vrcorn_model.brres", "map_model.brres"}
    course = {name: data for name, data in extract(args.course).items() if name not in scenery}
    (args.output / "Course").mkdir(parents=True, exist_ok=True)
    for files, relative in ((common, "Common.szs"), (course, "Course/beginner_course.szs")):
        path = args.output / relative
        path.write_bytes(pack_u8(files))
        if extract(path) != files:
            raise ValueError(f"U8 round trip failed for {path}")


if __name__ == "__main__":
    main()
