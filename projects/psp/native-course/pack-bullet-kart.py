"""Cook the original Bullet Bill kart meshes, textures and wait rig for PSP."""

from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import runpy
from struct import Struct

import numpy as np

from abmatt.brres.brres import Brres


HERE = Path(__file__).resolve().parent
HEADER = Struct("<8s6I")
PART = Struct("<3I")
TEXTURE = Struct("<3I")
VERTEX = Struct("<8f4BB3x")
MATERIALS = ("kill_eye_mat", "kill_body_mat", "kill_hand_mat")
TEXTURES = ("killer_all", "killer_light", "lm_0", "lm_1")


def append(bank, payload):
    bank.extend(bytes(-len(bank) % 16))
    offset = len(bank)
    bank.extend(payload)
    return offset


def triangles(shape, bones, uv_for):
    geometry = shape.get_decoded()
    faces = geometry.vertices.face_indices
    uv = uv_for(geometry, shape.material.layers[0])
    points = geometry.vertices.points
    normals = geometry.normals.points[geometry.normals.face_indices]
    colors = (geometry.colors.rgba_colors[geometry.colors.face_indices] if geometry.colors else
              np.full((*faces.shape, 4), 255, dtype=np.uint8))
    influences = geometry.influences.influences
    rigid = next(iter(influences.values())) if len(influences) == 1 else None
    mesh = bytearray()
    for face, texcoords, face_normals, tints in zip(faces, uv, normals, colors, strict=True):
        for index, coord, normal, rgba in zip(face, texcoords, face_normals, tints, strict=True):
            weight, = (rigid if rigid is not None else influences[index]).bone_weights.values()
            if weight.weight != 1:
                raise ValueError(f"{shape.name}: expected an authored rigid weight")
            mesh.extend(VERTEX.pack(*coord, *(points[index] * .01), *normal, *rgba, bones[weight.bone.name]))
    return mesh


def cook(source, converted):
    # The ABMatt decoder accesses aliases from pre-1.24 NumPy.
    if "float" not in vars(np):
        np.float = float
    if "int" not in vars(np):
        np.int = int

    raw = source.read_bytes()
    manifest = json.loads((converted / "item-mesh-channels.json").read_text())
    source_hash = sha256(raw).hexdigest()
    if manifest["source_sha256"][source.name] != source_hash:
        raise ValueError("Bullet Bill model differs from the texture and material extraction")

    resource = Brres(str(source), read_file=True)
    model = next(m for m in resource.models if m.name == "kart_killer")
    bone_ids = {bone.name: i for i, bone in enumerate(model.bones)}
    uv_for = runpy.run_path(str(HERE / "pack-course.py"))["uv_for"]
    rig_cook = runpy.run_path(str(HERE / "pack-driver-rig.py"))["cook"]
    rig = rig_cook(raw, model, resource.chr0, ("wait",), maya_segments=True)
    parts = []
    for i, name in enumerate(MATERIALS):
        shapes = [shape for shape in model.objects if shape.material.name == name]
        if not shapes or any(shape.material.layers[0].name != TEXTURES[0] for shape in shapes):
            raise ValueError(f"{name}: unexpected Bullet Bill base material")
        payload = b"".join(triangles(shape, bone_ids, uv_for) for shape in shapes)
        parts.append((i, payload))
    if any(shape.material.name not in MATERIALS for shape in model.objects):
        raise ValueError("Unexpected Bullet Bill polygon material")

    texture_table = json.loads((converted / "item-textures.json").read_text())
    textures = {r["texture"]: r for r in texture_table if r["archive"] == source.name}
    pixels = memoryview((converted / "item-textures.rgba").read_bytes())
    texture_at = HEADER.size + PART.size * len(parts)
    bank = bytearray(texture_at + TEXTURE.size * len(TEXTURES))
    for index, (material, payload) in enumerate(parts):
        offset = append(bank, payload)
        PART.pack_into(bank, HEADER.size + index * PART.size, material, len(payload) // VERTEX.size, offset)
    for index, name in enumerate(TEXTURES):
        level, = textures[name]["levels"]
        start, size = level["offset"], level["size"]
        if size != level["width"] * level["height"] * 4:
            raise ValueError(f"{name}: unexpected authored RGBA extent")
        offset = append(bank, pixels[start:start + size])
        TEXTURE.pack_into(bank, texture_at + index * TEXTURE.size, level["width"], level["height"], offset)
    rig_at = append(bank, rig)
    HEADER.pack_into(bank, 0, b"WCKILL01", len(bank), len(parts), len(TEXTURES), texture_at, rig_at, len(rig))
    return bank


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("converted", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    output = cook(args.source, args.converted)
    args.destination.write_bytes(output)
    print(f"Bullet Bill kart bytes={len(output)} sha256={sha256(output).hexdigest()}")


if __name__ == "__main__":
    main()
