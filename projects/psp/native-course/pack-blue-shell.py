"""Convert the authored Blue Shell body, wings and mip levels for the PSP renderer."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
from struct import Struct

import numpy as np


HEADER = Struct("<8s14I4f")
VERTEX = Struct("<2f4B6f")
ARCHIVE = "togezo_koura.brres"


def append(bank, payload):
    bank.extend(bytes(-len(bank) % 16))
    offset = len(bank)
    bank.extend(payload)
    return offset


def channel(bank, record):
    def array(description):
        start, size = description["offset"], description["size"]
        return np.frombuffer(bank[start:start + size], dtype=description["type"]).reshape(description["shape"])

    return array(record["values"])[array(record["indices"])]


def vertices(bank, mesh, layer):
    if mesh.get("linked_bone"):
        raise ValueError("Blue Shell render geometry has an unexpected linked bone")
    positions = channel(bank, mesh["positions"]).reshape(-1, 3)
    normals = channel(bank, mesh["normals"]).reshape(-1, 3)
    colors = channel(bank, mesh["colors"]).reshape(-1, 4)
    uv = channel(bank, mesh["texcoords"][0]).reshape(-1, 2)
    uv[:, 1] = 1.0 - uv[:, 1]
    uv *= np.asarray(layer["scale"])
    # Wii Maya texture matrix 8006B290 applies (1 - scaleT) before mirror wrapping.
    uv[:, 1] += 1.0 - layer["scale"][1]
    uv /= [2 if layer[axis] == 2 else 1 for axis in ("uwrap", "vwrap")]
    return b"".join(VERTEX.pack(*st, *rgba, *normal, *(point * .01))
                    for st, rgba, normal, point in zip(uv, colors, normals, positions, strict=True))


def texture(bank, record, mirror):
    for level in record["levels"]:
        offset, size = level["offset"], level["size"]
        pixels = bank[offset:offset+size]
        if not mirror:
            yield pixels
            continue
        image = np.frombuffer(pixels, dtype=np.uint8).reshape(level["height"], level["width"], 4)
        image = np.concatenate((image, image[:, ::-1]), axis=1)
        yield np.concatenate((image, image[::-1]), axis=0).tobytes()


def stage_inputs(material):
    return [tuple(stage[key] for key in
        ("sel_a", "sel_b", "sel_c", "sel_d", "sel_a_a", "sel_b_a", "sel_c_a", "sel_d_a"))
        for stage in material["stages"] if stage["enabled"]]


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("converted", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    root = args.converted
    meshes = json.loads((root / "item-mesh-channels.json").read_text())
    mesh_bank = memoryview((root / "item-mesh-channels.bin").read_bytes())
    texture_bank = memoryview((root / "item-textures.rgba").read_bytes())
    textures = {entry["texture"]: entry for entry in json.loads((root / "item-textures.json").read_text())
                if entry["archive"] == ARCHIVE}
    body, wings = [entry for entry in meshes["meshes"] if entry["archive"] == ARCHIVE]
    materials = meshes["materials"][ARCHIVE][body["model"]]
    body_material, wings_material = materials[body["material"]], materials[wings["material"]]
    base, highlight = body_material["layers"]
    wing_layer = wings_material["layers"][0]
    if (stage_inputs(body_material) != [(15, 8, 10, 6, 7, 4, 5, 7), (15, 8, 1, 0, 7, 7, 7, 0)] or
            stage_inputs(wings_material) != [(15, 8, 10, 15, 7, 4, 5, 7)] or
            any(m["cullmode"] != 2 or m["blend_enabled"] or not m["depth_update"]
                for m in (body_material, wings_material)) or
            any(layer["rotation"] != 0 or layer["translation"] != [0.0, 0.0]
                for layer in (base, wing_layer))):
        raise ValueError("Blue Shell materials do not match the native shell/wing draw passes")
    output = bytearray(HEADER.size)
    positions = [vertices(mesh_bank, mesh, layer) for mesh, layer in ((body, base), (wings, wing_layer))]
    offsets = [append(output, payload) for payload in positions]
    mips = []
    for layer, mirror, size in ((base, True, 64), (highlight, False, 32), (wing_layer, False, 64)):
        record = textures[layer["name"]]
        expected = [size >> index for index in range(3)]
        if [(l["width"], l["height"]) for l in record["levels"]] != [(n, n) for n in expected]:
            raise ValueError("Unexpected Blue Shell mip dimensions")
        mips.extend(append(output, pixels) for pixels in texture(texture_bank, record, mirror))
    HEADER.pack_into(output, 0, b"WCBLUE01", len(output), *(len(p) // VERTEX.size for p in positions),
                     *offsets, *mips, *highlight["scale"], *highlight["translation"])
    args.destination.write_bytes(output)
    print(f"Blue Shell body={len(positions[0]) // VERTEX.size // 3} triangles "
          f"wings={len(positions[1]) // VERTEX.size // 3} triangles "
          f"bytes={len(output)} sha256={sha256(output).hexdigest()}")


if __name__ == "__main__":
    main()
