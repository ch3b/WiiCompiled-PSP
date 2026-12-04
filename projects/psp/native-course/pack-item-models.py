"""Pack the authored item models and skeletal clips for the native PSP renderer."""

from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import runpy
from struct import Struct

import numpy as np

from abmatt.brres.brres import Brres


HERE = Path(__file__).resolve().parent
HEADER = Struct("<8s8I")
PART = Struct("<8I")
IMAGE = Struct("<3I")
MODELS = (
    ("bomb", "bomb", ("touchdown", "wait_a", "wait_b", "wait_c")),
    ("bombCore", "bombCore", ("bombCore",)),
    ("itemBoxNiseRtpa", "itemBoxNise", ()),
    ("itemBoxNiseRtpa", "itemBoxNiseMip", ()),
    ("gesso", "gesso", ("start", "attack", "attack_end")),
    ("kumo", "kumo", ("kumo",)),
    ("big_kinoko", "big_kinoko", ()),
    ("star", "star", ()),
    ("pow_bloc", "pow_bloc", ()),
    ("pow_bloc_plane", "pow_bloc_plane", ("attack1", "attack2", "attack3")),
)


def cook(resources, converted, output):
    if "float" not in vars(np):
        np.float = float
    if "int" not in vars(np):
        np.int = int
    mesh_tools = runpy.run_path(str(HERE / "pack-bullet-kart.py"))
    uv_for = runpy.run_path(str(HERE / "pack-course.py"))["uv_for"]
    rig_cook = runpy.run_path(str(HERE / "pack-driver-rig.py"))["cook"]
    append = mesh_tools["append"]
    textures = json.loads((converted / "item-textures.json").read_text())
    catalog = json.loads((converted / "item-mesh-channels.json").read_text())
    texture_bank = memoryview((converted / "item-textures.rgba").read_bytes())

    output.mkdir(parents=True, exist_ok=True)
    inventory = {}
    for archive, name, clips in MODELS:
        source = resources / (archive + ".brres")
        raw = source.read_bytes()
        if sha256(raw).hexdigest() != catalog["source_sha256"][source.name]:
            raise ValueError(f"{source.name} differs from the texture and material extraction")
        resource = Brres(str(source), read_file=True)
        model = next(m for m in resource.models if m.name == name)
        bone_ids = {bone.name: index for index, bone in enumerate(model.bones)}
        source_images = {r["texture"]: r for r in textures if r["archive"] == source.name}
        parts = []
        used_textures = {}
        for shape in model.objects:
            layers = shape.material.layers
            if not layers:
                raise ValueError(f"{name}/{shape.name} has no authored base map")
            for layer in layers:
                used_textures.setdefault(layer.name, len(used_textures))
            # A projected primary map receives projected coordinates on the
            # GU, so its vertex stream retains the source geometric UVs.
            def coordinates(geometry, layer):
                if layer.map_mode == 0:
                    return uv_for(geometry, layer)
                coords = geometry.texcoords[0].points[geometry.texcoords[0].face_indices].copy()
                coords[..., 1] = 1 - coords[..., 1]
                return coords

            vertices = mesh_tools["triangles"](shape, bone_ids, coordinates)
            parts.append((shape.material, vertices))
        rig = rig_cook(raw, model, resource.chr0, clips, maya_segments=model.scaling_rule == 2) if clips else b""
        texture_table = HEADER.size + len(parts) * PART.size
        bank = bytearray(texture_table + len(used_textures) * IMAGE.size)
        for index, (material, vertices) in enumerate(parts):
            offset = append(bank, vertices)
            alpha_compare = (material.comp0, material.comp1, material.ref1, material.logic)
            if alpha_compare == (7, 7, 0, 0):
                alpha = 0
            elif alpha_compare in ((6, 7, 0, 0), (6, 3, 255, 0)):
                alpha = material.ref0
            else:
                raise ValueError(f"{name}/{material.name}: unsupported authored alpha compare")
            PART.pack_into(bank, HEADER.size + index * PART.size, offset,
                           len(vertices) // mesh_tools["VERTEX"].size,
                           used_textures[material.layers[0].name],
                           material.cullmode, material.depth_update,
                           int(material.blend_enabled) | (material.blend_source << 8) | (material.blend_dest << 16),
                           material.layers[0].map_mode,
                           int(material.layers[0].uwrap != 0) | (int(material.layers[0].vwrap != 0) << 1) | (alpha << 8))
        for texture, index in used_textures.items():
            level = source_images[texture]["levels"][0]
            start, size = level["offset"], level["size"]
            pixels = texture_bank[start:start + size]
            if len(pixels) != level["width"] * level["height"] * 4:
                raise ValueError(f"{name}/{texture}: unexpected original texture extent")
            offset = append(bank, pixels)
            IMAGE.pack_into(bank, texture_table + index * IMAGE.size, level["width"], level["height"], offset)
        rig_offset = append(bank, rig) if rig else 0
        HEADER.pack_into(bank, 0, b"WCITEM04", len(bank), len(parts), len(used_textures),
                         texture_table, rig_offset, len(rig), len(clips), len(bone_ids))
        (output / (name + ".psp")).write_bytes(bank)
        inventory[name] = {
            "triangle_counts": [len(payload) // mesh_tools["VERTEX"].size // 3 for _, payload in parts],
            "textures": list(used_textures), "clips": clips, "sha256": sha256(bank).hexdigest(),
            "materials": catalog["materials"][source.name][name],
        }
    (output / "materials.json").write_text(json.dumps(inventory, indent=2) + "\n")
    print(f"Packed {len(inventory)} models, {sum(len(m['clips']) for m in inventory.values())} CHR0 clips")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("resources", type=Path)
    parser.add_argument("converted", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    cook(args.resources, args.converted, args.output)


if __name__ == "__main__":
    main()
