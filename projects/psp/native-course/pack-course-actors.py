"""Cook course actor meshes and rigid CHR0 transforms for PSP rendering."""

from collections import defaultdict
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import math
import runpy
import struct

import numpy as np


COURSE = runpy.run_path(str(Path(__file__).with_name("pack-course.py")))
FARM_MODELS = (
    ("cow", "cow", ("wait", "walk", "eat_st", "eat", "eat_ed", "run", "surprise")),
    ("choropu", "choropu", ("start", "jump")),
    ("choropu", "holl", ()),
)
GORGE_MODELS = (
    ("kinoko", "kinoko_r", ()),
    ("kinoko", "kinoko_g", ()),
    ("kinoko", "kinoko_d_r", ()),
    ("kinoko", "kinoko_d_g", ()),
    ("kinoko", "kinoko_kuki", ()),
    ("kinoko", "kinoko_d_kuki", ()),
    ("kinokoT1", "kinokoT1", ("kinokoT1",)),
    ("kuribo", "kuribo", ("walk_l", "walk_r")),
)
HEADER = struct.Struct("<8s5I")
MODEL = struct.Struct("<5If")
BATCH = struct.Struct("<5I")
CLIP = struct.Struct("<3I")
RIGID_VERTEX = struct.Struct("<2f4s3fI")
WEIGHTED_VERTEX = struct.Struct("<2f4s3fI2f")
MAX_BYTES = 512 * 1024


def actor_tables(archive, decoder, scratch, models, weighted):
    textures, actors, draws, clips = {}, [], [], []
    shared = {}
    for archive_name, model_name, animation_names in models:
        source = scratch / (archive_name + ".brres")
        source.write_bytes(archive[source.name])
        brres = COURSE["Brres"](str(source))
        model = next(model for model in brres.models if model.name == model_name)
        brres.models[:] = [model]
        bone_ids = {bone.name: i for i, bone in enumerate(model.bones)}
        animations = {animation.name: animation for animation in brres.chr0}
        images = {texture.name: COURSE["decode"](texture, decoder, scratch)
                  for texture in brres.textures}
        material_textures = {layer.name for material in model.materials for layer in material.layers}
        if material_textures - images.keys() and not shared:
            terrain = scratch / "course_model.brres"
            terrain.write_bytes(archive[terrain.name])
            shared = {texture.name: texture for texture in COURSE["Brres"](str(terrain)).textures}
        for name in sorted(material_textures - images.keys()):
            images[name] = COURSE["decode"](shared[name], decoder, scratch)
        batches = defaultdict(list)
        COURSE["model_batches"](brres, False, images, textures, batches, driving=True,
                                skin_bones=bone_ids, weighted_skin=weighted)
        corners = []
        first_draw, first_clip = len(draws), len(clips)
        for (texture, flags, _, _, _), triangles in batches.items():
            vertices, indices = {}, []
            for vertex in (vertex for triangle in triangles for vertex in triangle):
                indices.append(vertices.setdefault(vertex, len(vertices)))
            if len(vertices) > 1024 or len(indices) > 4096:
                raise ValueError(f"course actor draw exceeds PSP bounds: {model_name}")
            corners.extend(vertex[3:] for vertex in vertices)
            draws.append((texture, flags, vertices, indices))
        mesh = np.array(corners, dtype=np.float32)
        positions = np.column_stack((mesh[:, :3], np.ones(len(mesh), dtype=np.float32)))
        bindings = mesh[:, 3].astype(np.uint32)
        radius_squared = float(np.max(np.sum(mesh[:, :3] ** 2, axis=1)))

        raw = source.read_bytes()
        for name in animation_names:
            animation = animations[name]
            frames = bytearray()
            for frame in range(animation.framecount):
                pose = COURSE["driver_pose"](animation, model, raw, frame)
                matrices = np.array([pose[bone.name][:3] for bone in model.bones], dtype="<f4")
                matrices[:, :, 3] *= COURSE["SCALE"]
                if not np.isfinite(matrices).all():
                    raise ValueError(f"invalid {model_name} transform in {name} frame {frame}")
                frames.extend(matrices.tobytes())
                if weighted:
                    animated = np.einsum("nij,nj->ni", matrices[bindings & 255], positions) * mesh[:, 4:5]
                    animated += np.einsum("nij,nj->ni", matrices[bindings >> 8], positions) * mesh[:, 5:6]
                else:
                    animated = np.einsum("nij,nj->ni", matrices[bindings], positions)
                radius_squared = max(radius_squared, float(np.max(np.sum(animated ** 2, axis=1))))
            clips.append((animation.framecount, int(animation.loop), frames))
        # Round up to the next representable PSP radius for a conservative cull.
        radius = float(np.nextafter(np.float32(math.sqrt(radius_squared)), np.float32(np.inf)))
        actors.append((first_draw, len(batches), first_clip, len(animation_names), len(bone_ids), radius))
    return textures, actors, draws, clips


def pack(course, decoder, output):
    magic, models = {
        "farm_course": (b"WCFARM01", FARM_MODELS),
        "kinoko_course": (b"WCGORG01", GORGE_MODELS),
    }[course.stem]
    weighted = magic == b"WCGORG01"
    vertex_header = WEIGHTED_VERTEX if weighted else RIGID_VERTEX
    with TemporaryDirectory() as tmp:
        tables = actor_tables(COURSE["EXTRACT"](course), decoder, Path(tmp), models, weighted)
    textures, actors, draws, clips = tables
    texture_header = COURSE["TEXTURE"]
    texture_at = HEADER.size + len(actors) * MODEL.size
    draw_at = texture_at + len(textures) * texture_header.size
    clip_at = draw_at + len(draws) * BATCH.size
    data = bytearray(clip_at + len(clips) * CLIP.size)

    def append(blob):
        data.extend(bytes(-len(data) % 16))
        start = len(data)
        data.extend(blob)
        return start

    for index, actor in enumerate(actors):
        MODEL.pack_into(data, HEADER.size + index * MODEL.size, *actor)
    texture_ids = {}
    for index, (key, (width, height, flags, pixels)) in enumerate(textures.items()):
        texture_ids[key] = index
        texture_header.pack_into(data, texture_at + index * texture_header.size,
                                 append(pixels), width, height, flags, key[1] != 0, key[2] != 0)
    for index, (key, flags, vertices, indices) in enumerate(draws):
        points_at = append(b"".join(vertex_header.pack(*vertex) for vertex in vertices))
        indices_at = append(struct.pack(f"<{len(indices)}H", *indices))
        BATCH.pack_into(data, draw_at + index * BATCH.size, points_at, indices_at,
                        len(vertices), len(indices), texture_ids[key] | flags << 16)
    for index, (frames, loop, matrices) in enumerate(clips):
        CLIP.pack_into(data, clip_at + index * CLIP.size, append(matrices), frames, loop)
    if len(data) > MAX_BYTES:
        raise ValueError(f"course actor pack exceeds {MAX_BYTES} bytes")
    HEADER.pack_into(data, 0, magic, len(data), len(actors), len(textures), len(draws), len(clips))
    output.write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.course, args.decoder, args.output)
