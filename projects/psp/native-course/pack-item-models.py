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
POW_MATERIAL_HEADER = Struct("<8sI")
POW_MATERIAL_FRAME = Struct("<4B5f")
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


def cloud_material_animation(resource, model, texture_ids):
    # The Cloud uses authored projected light maps in addition to its
    # geometric UV layer. Keep their independent SRT and combiner state.
    expected = {
        "kumo_body_m": ("kumo_body", "lm_0", "lm_1"),
        "kumo_eye_m": ("kumo_eye.0", "kumo"),
        "thunder_m": ("thn_ref4i", "kumo"),
    }
    # All source Cloud stages use the regular clamped additive TEV
    # combiner. Keep their order explicit so the PSP passes can validate
    # the intermediates before composing them.
    source_stages = {
        "kumo_body_m": ((1, (15, 8, 11, 10), (7, 7, 7, 7)),
                        (0, (15, 8, 0, 4), (7, 4, 5, 7)),
                        (2, (15, 8, 1, 0), (6, 7, 7, 7))),
        "kumo_eye_m": ((0, (15, 10, 8, 15), (7, 7, 7, 7)),
                       (1, (15, 12, 8, 0), (7, 7, 7, 0))),
        "thunder_m": ((0, (15, 10, 8, 15), (7, 7, 7, 7)),
                      (1, (14, 4, 8, 0), (7, 7, 7, 0))),
    }
    track, = resource.clr0
    animation, = track.animations
    colors, = animation.entries
    if (track.name, track.framecount, bool(track.loop), animation.name,
            animation.entry_masks, [i for i, enabled in enumerate(animation.flags) if enabled]) != (
            "kumo", 16, False, "kumo_body_m", [(0, 0, 255, 255)], [5]):
        raise ValueError("Unexpected Thunder Cloud color track")
    if len(colors) != track.framecount:
        raise ValueError("Unexpected Thunder Cloud color sample count")

    layer_record = Struct("<4B5f")
    stage_record = Struct("<20B")
    result = bytearray(Struct("<8s4I").pack(
        b"WCCLDM01", len(model.objects), len(colors), 5, 0xffff0000))
    for color in colors:
        result.extend(bytes(color))
    for shape in model.objects:
        material = shape.material
        layers = material.layers
        if expected.get(material.name) != tuple(layer.name for layer in layers):
            raise ValueError("Unexpected Thunder Cloud texture layer order")
        stages = [stage for stage in material.shader.stages if stage.enabled]
        if tuple((stage.map_id, (stage.sel_a, stage.sel_b, stage.sel_c, stage.sel_d),
                  (stage.sel_a_a, stage.sel_b_a, stage.sel_c_a, stage.sel_d_a))
                 for stage in stages) != source_stages[material.name]:
            raise ValueError("Unexpected Thunder Cloud combiner inputs")
        if any((stage.bias, stage.oper, stage.clamp, stage.scale, stage.dest) != (0, 0, 1, 0, 0)
               for stage in stages):
            raise ValueError("Unexpected Thunder Cloud color operation")

        if any(stage.ind_matrix or stage.ind_use_prev or stage.map_id >= len(layers)
               for stage in stages):
            raise ValueError("Unsupported Thunder Cloud texture stage")
        result.extend(bytes((len(layers), len(stages), material.textureMatrixMode, 0)))
        for layer in layers:
            result.extend(layer_record.pack(texture_ids[layer.name], layer.map_mode,
                                            layer.uwrap, layer.vwrap, *layer.scale,
                                            layer.rotation, *layer.translation))
        for stage in stages:
            result.extend(stage_record.pack(
                stage.map_id, stage.coord_id, stage.raster_color, stage.constant,
                stage.constant_a, stage.sel_a, stage.sel_b, stage.sel_c, stage.sel_d,
                stage.bias, stage.oper, stage.clamp, stage.scale, stage.dest,
                stage.sel_a_a, stage.sel_b_a, stage.sel_c_a, stage.sel_d_a,
                stage.texture_swap_sel, stage.raster_swap_sel))
            result.extend(bytes((stage.bias_a, stage.oper_a, stage.clamp_a,
                                 stage.scale_a, stage.dest_a)))
        for register in (*material.colors, *material.constant_colors):
            result.extend(Struct("<4h").pack(*register))
    return result


def pow_material_animation(resource, model, srt_samples):
    if tuple(shape.material.name for shape in model.objects) != ("pow_bloc_m", "pow_bloc_dark"):
        raise ValueError("Unexpected POW material draw order")
    normal, dark = (shape.material for shape in model.objects)
    if tuple(layer.name for layer in dark.layers) != ("pow_bloc", "pow_bloc_light") or (
        tuple(layer.name for layer in normal.layers) != ("pow_bloc",)
    ):
        raise ValueError("Unexpected POW texture order")
    if tuple(dark.colors[2]) != (0, 255, 33, 0) or any(
        any(material.colors[1]) or material.constant_colors[2][3] != 200
        for material in (dark, normal)
    ):
        raise ValueError("Unexpected POW combiner registers")
    material = dark
    color_clip = next(clip for clip in resource.clr0 if clip.name == model.name)
    color, = color_clip.animations
    transform = material.srt0
    count = color_clip.framecount
    if (color.name, color.entry_masks, count, bool(color_clip.loop)) != (
        material.name, [(255, 255, 0, 255)], 60, True
    ) or [i for i, animated in enumerate(color.flags) if animated] != [5]:
        raise ValueError("Unexpected POW color track")
    if (transform.framecount, bool(transform.loop), material.textureMatrixMode) != (count, True, 0):
        raise ValueError("Unexpected POW texture animation")
    highlight = transform.get_tex_animation_by_id(1).animations
    channels = ("xscale", "yscale", "rot", "xtranslation", "ytranslation")
    samples = [srt_samples(highlight[key], count) for key in channels]
    if np.any(samples[2]):
        raise ValueError("Unsupported rotating POW highlight")
    rgba, = color.entries
    if len(rgba) != count:
        raise ValueError("Unexpected POW color sample count")
    return POW_MATERIAL_HEADER.pack(b"WCPMAT01", count) + b"".join(
        POW_MATERIAL_FRAME.pack(*color, *srt)
        for color, *srt in zip(rgba, *samples, strict=True)
    )


def cook(resources, converted, output):
    if "float" not in vars(np):
        np.float = float
    if "int" not in vars(np):
        np.int = int
    mesh_tools = runpy.run_path(str(HERE / "pack-bullet-kart.py"))
    course_tools = runpy.run_path(str(HERE / "pack-course.py"))
    uv_for = course_tools["uv_for"]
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
        if name == "kumo":
            playback = cloud_material_animation(resource, model, used_textures)
            (output / "cloud-material.psp").write_bytes(playback)
            inventory[name]["material_animation_sha256"] = sha256(playback).hexdigest()
        if name == "pow_bloc_plane":
            playback = pow_material_animation(resource, model, course_tools["srt_samples"])
            (output / "pow-material.psp").write_bytes(playback)
            inventory[name]["material_animation_sha256"] = sha256(playback).hexdigest()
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
